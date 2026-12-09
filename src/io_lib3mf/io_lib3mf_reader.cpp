/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "io_lib3mf_reader.h"

#include "../base/brep_utils.h"
#include "../base/caf_utils.h"
#include "../base/cpp_utils.h"
#include "../base/document.h"
#include "../base/math_const.h"
#include "../base/math_utils.h"
#include "../base/messenger.h"
#include "../base/mesh_utils.h"
#include "../base/string_conv.h"
#include "../base/task_progress.h"
#include "../base/xcaf.h"

#include <gp_Quaternion.hxx>
#include <Poly_MergeNodesTool.hxx>
#include <Poly_Triangulation.hxx>
#include <RWMesh_CafReader.hxx>
#include <RWMesh_NodeAttributes.hxx>
#include <TDataStd_Name.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_VisMaterial.hxx>

#include <gsl/util>
#include <cmath>
#include <exception>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace Mayo::IO {

// Used in io_lib3mf.cpp
Lib3MF::PWrapper lib3mfWrapper()
{
    static Lib3MF::PWrapper wrapper = Lib3MF::CWrapper::loadLibrary();
    return wrapper;
}

namespace {

double getUnitScale(Lib3MF::eModelUnit unit)
{
    // lib3MF model units converted to OCCT's millimetre convention
    switch (unit) {
    case Lib3MF::eModelUnit::MicroMeter: return 0.001;
    case Lib3MF::eModelUnit::MilliMeter: return 1.;
    case Lib3MF::eModelUnit::CentiMeter: return 10.;
    case Lib3MF::eModelUnit::Inch: return 25.4;
    case Lib3MF::eModelUnit::Foot: return 304.8;
    case Lib3MF::eModelUnit::Meter: return 1000.;
    default: return 1.;
    }
}

gp_Pnt transformPoint(const gp_Pnt& point, const Lib3MF::sTransform& trsf, double unitScale)
{
    // lib3MF's affine transform stores the 3x3 matrix in the first three rows and translation in
    // the fourth row (row-vector convention: p' = p * M + t)
    const double px = point.X();
    const double py = point.Y();
    const double pz = point.Z();

    const auto& tf = trsf.m_Fields;
    const double tx = (tf[0][0] * px) + (tf[1][0] * py) + (tf[2][0] * pz) + tf[3][0];
    const double ty = (tf[0][1] * px) + (tf[1][1] * py) + (tf[2][1] * pz) + tf[3][1];
    const double tz = (tf[0][2] * px) + (tf[1][2] * py) + (tf[2][2] * pz) + tf[3][2];
    return {tx * unitScale, ty * unitScale, tz * unitScale};
}

double determinant(const Lib3MF::sTransform& trsf)
{
    const auto& tf = trsf.m_Fields;
    return
          tf[0][0] * (tf[1][1] * tf[2][2] - tf[1][2] * tf[2][1])
        - tf[0][1] * (tf[1][0] * tf[2][2] - tf[1][2] * tf[2][0])
        + tf[0][2] * (tf[1][0] * tf[2][1] - tf[1][1] * tf[2][0])
    ;
}

// `first` then `second` (row-vector convention): `result = first * second` as 4x4 affine matrices
Lib3MF::sTransform multiply(const Lib3MF::sTransform& first, const Lib3MF::sTransform& second)
{
    Lib3MF::sTransform result = first;
    for (int c = 0; c < 3; ++c) {
        for (int r = 0; r < 4; ++r) {
            double sum = 0.;
            for (int k = 0; k < 3; ++k)
                sum += static_cast<double>(first.m_Fields[r][k]) * second.m_Fields[k][c];

            if (r == 3)
                sum += second.m_Fields[3][c];

            result.m_Fields[r][c] = static_cast<float>(sum);
        }
    }

    return result;
}

bool isIdentity(const Lib3MF::sTransform& trsf)
{
    constexpr double tol = 1e-9;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 3; ++c) {
            const double expected = (r == c) ? 1. : 0.;
            if (std::abs(trsf.m_Fields[r][c] - expected) > tol)
                return false;
        }
    }

    return true;
}

// Rotation + translation only: orthonormal 3x3 part and positive determinant (no scale, no shear,
// no mirror). Only such transforms can be stored as a TopLoc_Location
bool isRigid(const Lib3MF::sTransform& trsf)
{
    constexpr double tol = 1e-5; // lib3MF stores single precision floats
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j <= i; ++j) {
            double dot = 0.;
            for (int k = 0; k < 3; ++k)
                dot += static_cast<double>(trsf.m_Fields[i][k]) * trsf.m_Fields[j][k];

            if (std::abs(dot - (i == j ? 1. : 0.)) > tol)
                return false;
        }
    }

    return determinant(trsf) > 0.;
}

// Converts a rigid 3MF transform to a location. Object geometry is already scaled by `unitScale`
// (see createOccFaceMesh()), so the translation part must be scaled the same way
TopLoc_Location toLocation(const Lib3MF::sTransform& trsf, double unitScale)
{
    const auto& tf = trsf.m_Fields;

    // 3MF is row-vector (p' = p * M), OCCT is column-vector (p' = R * p): R = transpose(M)
    gp_Mat rotation;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            rotation.SetValue(j + 1, i + 1, tf[i][j]);
    }

    gp_Quaternion quaternion;
    quaternion.SetMatrix(rotation); // Also discards the small float rounding errors of the matrix

    const gp_Vec translation(tf[3][0] * unitScale, tf[3][1] * unitScale, tf[3][2] * unitScale);

    gp_Trsf occTrsf;
    occTrsf.SetTransformation(quaternion, translation);
    return occTrsf;
}

Lib3MF::PObject toObject(Lib3MF::PResource resource)
{
     return std::dynamic_pointer_cast<Lib3MF::CObject>(resource);
}

Quantity_ColorRGBA toOccColor(const Lib3MF::sColor& c)
{
    return Quantity_ColorRGBA{
        Quantity_Color{c.m_Red/255.f, c.m_Green/255.f, c.m_Blue/255.f, Quantity_TOC_sRGB},
        c.m_Alpha/255.f
    };
}

class Lib3mfCafBuilder : public RWMesh_CafReader {
public:
    void addRoot(const TopoDS_Shape& shape)
    {
        if (!shape.IsNull())
            myRootShapes.Append(shape);
    }

    void setAttributes(const TopoDS_Shape& shape, const RWMesh_NodeAttributes& attributes)
    {
        if (shape.IsNull())
            return;

        // RWMesh_CafReader looks up product attributes using the shape without
        // location. It separately looks up instance attributes using the
        // located shape, when one exists.
        const TopoDS_Shape productShape = shape.Located(TopLoc_Location{});
        this->bindAttributes(productShape, attributes);

        if (!shape.Location().IsIdentity())
            this->bindAttributes(shape, attributes);
    }

    NCollection_Sequence<TDF_Label> build()
    {
        auto doc = DocumentPtr::DownCast(this->Document());

        const NCollection_Sequence<TDF_Label> seqMark = doc->xcaf().topLevelFreeShapes();

        // Use OCCT's own XDE population logic: names, styles, assembly references, component reuse
        // and UpdateAssemblies()
        this->fillDocument();

        return doc->xcaf().diffTopLevelFreeShapes(seqMark);
    }

private:
    void bindAttributes(const TopoDS_Shape& shape, const RWMesh_NodeAttributes& attributes)
    {
        if (myAttribMap.IsBound(shape))
            myAttribMap.UnBind(shape);

        myAttribMap.Bind(shape, attributes);
    }

    // Pure virtual function in RWMesh_CafReader
    bool performMesh(
            std::istream&, const TCollection_AsciiString&, const Message_ProgressRange&, const bool
        ) override
    {
        return false;
    }
};

void lib3mfReadProgressCallback(
        bool* abort, double progressValue, Lib3MF::eProgressIdentifier /*id*/, void* userData
    )
{
    if (abort)
        *abort = false;

    if (!userData)
        return;

    auto progress = reinterpret_cast<TaskProgress*>(userData);
    if (abort && progress->isAbortRequested())
        *abort = true;

    if (progressValue >= 0.)
        progress->setValue(progressValue * 100.);
}

} // namespace

// State shared by the recursive object conversion in transfer()
struct Lib3mfReader::TransferContext
{
    //const XCaf* xcaf{nullptr};
    Lib3mfCafBuilder* builder{nullptr};

    double unitScale{1.};
    Lib3MF::sTransform identity;

    // One OCCT prototype shape per 3MF object. Located occurrences are created from this shared,
    // location-free prototype by RWMesh_CafReader
    std::unordered_map<Lib3MF_uint32, TopoDS_Shape> prototypes;

    // Objects being converted, to detect cyclic component references in invalid files
    std::unordered_set<Lib3MF_uint32> resolving;
};

bool Lib3mfReader::readFile(const FilePath& filepath, TaskProgress* progress)
{
    m_model.reset();
    m_baseFilename = filepath.stem();

    try {
        m_model = lib3mfWrapper()->CreateModel();
        auto reader = m_model->QueryReader("3mf");
        if (!reader) {
            m_model.reset();
            this->messenger()->emitError("Failed to create the 3MF reader");
            return false;
        }

        reader->SetProgressCallback(&lib3mfReadProgressCallback, progress);
        reader->ReadFromFile(filepath.u8string());
        return true;
    }
    catch (const std::exception& err) {
        m_model.reset();
        this->messenger()->emitError(err.what());
    }

    return false;
}

NCollection_Sequence<TDF_Label> Lib3mfReader::transfer(DocumentPtr doc, TaskProgress* progress)
{
    if (!m_model || !doc)
        return {};

    auto buildItems = m_model->GetBuildItems();
    const Lib3MF_uint64 itemCount = buildItems->Count();
    if (itemCount == 0)
        return {};

    Lib3mfCafBuilder cafBuilder;
    cafBuilder.SetDocument(doc);

    TransferContext ctx;
    ctx.builder = &cafBuilder;
    ctx.unitScale = getUnitScale(m_model->GetUnit());
    ctx.identity = lib3mfWrapper()->GetIdentityTransform();

    // The build-item iterator starts before its first item
    for (Lib3MF_uint64 i = 0; i < itemCount; ++i) {
        // Updated first so that the `continue` statements below can't stall the progress
        if (progress) {
            progress->setValue(MathUtils::toPercent(i + 1, 0, itemCount));
            if (progress->isAbortRequested())
                return {};
        }

        if (!buildItems->MoveNext())
            break;

        const auto buildItem = buildItems->GetCurrent();
        if (!buildItem)
            continue;

        const auto objectId = buildItem->GetObjectResourceID();
        const Lib3MF::PObject object = toObject(m_model->GetResourceByID(objectId));
        if (!object)
            continue;

        Lib3MF::sTransform itemTrsf = ctx.identity;
        if (buildItem->HasObjectTransform())
            itemTrsf = buildItem->GetObjectTransform();

        TopoDS_Shape rootShape;

        if (isRigid(itemTrsf)) {
            // Preserve rigid BuildItem transforms as root locations
            rootShape = this->createObjectShape(ctx, objectId, ctx.identity);
            if (!rootShape.IsNull())
                rootShape = rootShape.Moved(toLocation(itemTrsf, ctx.unitScale));
        }
        else {
            // Scale, shear and mirror transforms are baked into geometry
            rootShape = this->createObjectShape(ctx, objectId, itemTrsf);
        }

        if (rootShape.IsNull())
            continue;

        cafBuilder.addRoot(rootShape);
    }

    return cafBuilder.build();
}

TopoDS_Shape Lib3mfReader::createObjectShape(
        TransferContext& ctx, Lib3MF_uint32 objectId, const Lib3MF::sTransform& bake
    )
{
    const bool isBaked = !isIdentity(bake);

    if (!isBaked) {
        const auto it = ctx.prototypes.find(objectId);
        if (it != ctx.prototypes.end())
            return it->second;
    }

    if (!ctx.resolving.insert(objectId).second) {
        this->messenger()->emitError("3MF components reference themselves, ignoring the cycle");
        return {};
    }

    auto resolveGuard = gsl::finally([&] { ctx.resolving.erase(objectId); });

    const Lib3MF::PObject object = toObject(m_model->GetResourceByID(objectId));
    if (!object)
        return {};

    TopoDS_Shape shape;

    if (object->IsMeshObject()) {
        const auto mesh = m_model->GetMeshObjectByID(objectId);
        if (!mesh)
            return {};

        shape = createOccFaceMesh(mesh, bake, ctx.unitScale);
        if (shape.IsNull())
            return {};
    }
    else if (object->IsComponentsObject()) {
        const auto componentsObject = m_model->GetComponentsObjectByID(objectId);
        if (!componentsObject)
            return {};

        TopoDS_Compound compound = BRepUtils::makeEmptyCompound();
        bool hasComponent = false;

        const Lib3MF_uint32 componentCount = componentsObject->GetComponentCount();
        for (Lib3MF_uint32 i = 0; i < componentCount; ++i) {
            const auto component = componentsObject->GetComponent(i);
            if (!component)
                continue;

            Lib3MF::sTransform componentTrsf = ctx.identity;
            if (component->HasTransform())
                componentTrsf = component->GetTransform();

            const Lib3MF_uint32 childId = component->GetObjectResourceID();

            TopoDS_Shape childShape;
            if (!isBaked && isRigid(componentTrsf)) {
                // Preserve the component transform as a location
                childShape = this->createObjectShape(ctx, childId, ctx.identity);
                if (!childShape.IsNull())
                    childShape = childShape.Moved(toLocation(componentTrsf, ctx.unitScale));
            }
            else {
                // Component transform is applied before the parent bake transform
                childShape = this->createObjectShape(ctx, childId, multiply(componentTrsf, bake));
            }

            if (childShape.IsNull())
                continue;

            BRepUtils::addShape(&compound, childShape);
            hasComponent = true;
        }

        if (!hasComponent)
            return {};

        shape = compound;
    }
    else {
        return {};
    }

    // Register the object attributes against the resulting shape
    RWMesh_NodeAttributes attributes;
    attributes.Name = to_OccAsciiString(object->GetName());
    if (attributes.Name.IsEmpty())
        attributes.Name = to_OccAsciiString(m_baseFilename.string());

    if (object->IsMeshObject())
        applyMeshObjectStyle(attributes, m_model, m_model->GetMeshObjectByID(objectId));

    ctx.builder->setAttributes(shape, attributes);

    if (!isBaked)
        ctx.prototypes.emplace(objectId, shape);

    return shape;
}

void Lib3mfReader::applyMeshObjectStyle(
        RWMesh_NodeAttributes& attrs, const Lib3MF::PModel& model, const Lib3MF::PMeshObject& mesh
    )
{
    if (!model || !mesh)
        return;

    Lib3MF_uint32 resourceId = 0;
    Lib3MF_uint32 propertyId = 0;

    if (!mesh->GetObjectLevelProperty(resourceId, propertyId))
        return;

    const Lib3MF::ePropertyType propertyType = model->GetPropertyTypeByID(resourceId);

    if (propertyType == Lib3MF::ePropertyType::Colors) {
        const auto colorGroup = model->GetColorGroupByID(resourceId);
        if (colorGroup)
            attrs.Style.SetColorSurf(toOccColor(colorGroup->GetColor(propertyId)));
    }
    else if (propertyType == Lib3MF::ePropertyType::BaseMaterial) {
        const auto materialGroup = model->GetBaseMaterialGroupByID(resourceId);
        if (materialGroup) {
            const Quantity_ColorRGBA color = toOccColor(materialGroup->GetDisplayColor(propertyId));

            auto material = makeOccHandle<XCAFDoc_VisMaterial>();
            XCAFDoc_VisMaterialPBR pbr;
            pbr.BaseColor = color;
            pbr.Metallic = 0.f;
            pbr.Roughness = 0.8f;
            material->SetPbrMaterial(pbr);

            attrs.Style.SetMaterial(material);
            attrs.Style.SetColorSurf(color);
        }
    }

    // TexCoord properties are triangle-level texture bindings in 3MF
    // They require splitting the mesh by property/material and carrying
    // per-corner UVs; they are not an object-level style and are not handled
    // by this object-level style adapter
}

TopoDS_Face Lib3mfReader::createOccFaceMesh(
        const Lib3MF::PMeshObject& mesh, const Lib3MF::sTransform& transform, double unitScale
    )
{
    const Lib3MF_uint32 vertexCount = mesh->GetVertexCount();
    const Lib3MF_uint32 triangleCount = mesh->GetTriangleCount();

    if (vertexCount == 0 || triangleCount == 0)
        return {};

    // Bulk reads: one call each instead of one call per vertex/triangle
    std::vector<Lib3MF::sPosition> vertices;
    std::vector<Lib3MF::sTriangle> triangles;
    mesh->GetVertices(vertices);
    mesh->GetTriangleIndices(triangles);
    if (vertices.size() != vertexCount || triangles.size() != triangleCount)
        return {};

    // Validate indices once, so that Node() can't be called out of range
    for (const Lib3MF::sTriangle& triangle : triangles) {
        for (const Lib3MF_uint32 index : triangle.m_Indices) {
            if (index >= vertexCount)
                return {};
        }
    }

    std::vector<gp_Pnt> points;
    points.reserve(vertexCount);
    for (const Lib3MF::sPosition& vertex : vertices) {
        const gp_Pnt point{vertex.m_Coordinates[0], vertex.m_Coordinates[1], vertex.m_Coordinates[2]};
        points.push_back(transformPoint(point, transform, unitScale));
    }

    const bool reverseWinding = determinant(transform) < 0.;

    // Smooth angle: nodes are merged only if the normals of their triangles are within this angle,
    // merge tolerance 0: only exactly coincident points are merged
    constexpr double mergeAngle = MathUtils::degreeToRadian(30.);
    //constexpr double mergeAngle = MathConst::pi / 2.;
    Poly_MergeNodesTool mergeTool(mergeAngle, 0., static_cast<int>(triangleCount));
    for (const Lib3MF::sTriangle& triangle : triangles) {
        const auto& idx = triangle.m_Indices;
        const gp_XYZ nodes[3] = {
            points[idx[0]].Coord(),
            points[reverseWinding ? idx[2] : idx[1]].Coord(),
            points[reverseWinding ? idx[1] : idx[2]].Coord()
        };
        mergeTool.AddTriangle(nodes);
    }

    OccHandle<Poly_Triangulation> triangulation = mergeTool.Result();
    if (triangulation.IsNull() || triangulation->NbTriangles() == 0)
        return {};

    // Nodes are already split at the creases, so averaging normals is now safe
    if (!triangulation->HasNormals())
        triangulation->ComputeNormals();

    return BRepUtils::makeFace(triangulation);
}

} // namespace Mayo::IO
