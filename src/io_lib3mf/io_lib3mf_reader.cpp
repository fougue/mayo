/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "io_lib3mf_reader.h"

#include "../base/brep_utils.h"
#include "../base/caf_utils.h"
#include "../base/document.h"
#include "../base/math_const.h"
#include "../base/math_utils.h"
#include "../base/messenger.h"
#include "../base/mesh_utils.h"
#include "../base/string_conv.h"
#include "../base/task_progress.h"
#include "../base/xcaf.h"

#include <gp_Quaternion.hxx>
#include <Image_Texture.hxx>
#include <Poly_MergeNodesTool.hxx>
#include <Poly_Triangulation.hxx>
#include <TDataStd_Name.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_VisMaterial.hxx>

#include <gsl/util>
#include <exception>
#include <string>
#include <string_view>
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
    // lib3MF model units converted to OCCT's millimetre convention.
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
        c.m_Red/255.f, c.m_Green/255.f, c.m_Blue/255.f, c.m_Alpha/255.f
    };
}

} // namespace

// State shared by the recursive object conversion in transfer()
struct Lib3mfReader::TransferContext
{
    const XCaf* xcaf{nullptr};
    double unitScale = 1.;
    Lib3MF::sTransform identity;

    // XCAF "prototypes" (one label per 3MF object), reused by every instance of the object
    std::unordered_map<Lib3MF_uint32, TDF_Label> prototypes;

    // Objects being converted, to detect cyclic component references in invalid files
    std::unordered_set<Lib3MF_uint32> resolving;

    // 3MF resource ID -> XCAF material label
    //std::unordered_map<Lib3mfReader::ObjectProperty, TDF_Label> materials;

    // 3MF texture resource ID -> OCCT image texture
    std::unordered_map<Lib3MF_uint32, OccHandle<Image_Texture>> textures;
};

bool Lib3mfReader::readFile(const FilePath& filepath, TaskProgress* /*progress*/)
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

    NCollection_Sequence<TDF_Label> result;

    try {
        auto buildItems = m_model->GetBuildItems();
        const Lib3MF_uint64 itemCount = buildItems->Count();
        if (itemCount == 0)
            return result;

        TransferContext ctx;
        ctx.xcaf = &doc->xcaf();
        ctx.unitScale = getUnitScale(m_model->GetUnit());
        ctx.identity = lib3mfWrapper()->GetIdentityTransform();

        // The build-item iterator starts before its first item
        for (Lib3MF_uint64 i = 0; i < itemCount; ++i) {
            // Updated first so that the `continue` statements below can't stall the progress
            if (progress)
                progress->setValue(MathUtils::toPercent(i + 1, 0, itemCount));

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

            const bool isMesh = object->IsMeshObject();

            TDF_Label rootLabel;
            if (isMesh) {
                // A mesh build item can directly become a shape, without an intermediate assembly
                const TopoDS_Face face = createOccFaceMesh(
                    m_model->GetMeshObjectByID(objectId), itemTrsf, ctx.unitScale
                );
                if (face.IsNull())
                    continue;

                rootLabel = doc->newEntityShapeLabel();
                if (rootLabel.IsNull())
                    continue;

                ctx.xcaf->shapeTool()->SetShape(rootLabel, face);
            }
            else {
                if (isRigid(itemTrsf)) {
                    TDF_Label prototypeLabel = this->createObjectLabel(ctx, objectId, ctx.identity);
                    if (prototypeLabel.IsNull())
                        continue;

                    const TopoDS_Shape prototypeShape = ctx.xcaf->shapeTool()->GetShape(prototypeLabel);
                    if (prototypeShape.IsNull())
                        continue;

                    TopoDS_Shape instanceShape = prototypeShape;
                    instanceShape.Move(toLocation(itemTrsf, ctx.unitScale));

                    // Add a top-level instance without creating an assembly wrapper
                    rootLabel = ctx.xcaf->shapeTool()->AddShape(instanceShape, false);
                    if (rootLabel.IsNull())
                        continue;
                }
                else {
                    // Non-rigid transforms are baked into a dedicated copy
                    rootLabel = this->createObjectLabel(ctx, objectId, itemTrsf);
                    if (rootLabel.IsNull())
                        continue;
                }
            }

            std::string name = object->GetName();
            if (name.empty())
                name = m_baseFilename.string();

            TDataStd_Name::Set(rootLabel, to_OccExtString(name));
            result.Append(rootLabel);
        }

        // Rebuild the compound shape of each assembly from its components
        ctx.xcaf->shapeTool()->UpdateAssemblies();
    }
    catch (const std::exception& err) {
        this->messenger()->emitError(err.what());
    }

    return result;
}

std::optional<Lib3mfReader::ObjectProperty>
Lib3mfReader::getMeshObjectProperty(const Lib3MF::PMeshObject& mesh)
{
    if (!mesh)
        return std::nullopt;

    ObjectProperty property;
    const bool isValid = mesh->GetObjectLevelProperty(property.resourceId, property.propertyId);
    if (!isValid)
        return std::nullopt;

    return property;
}

// Returns the XCAF label of a 3MF object (mesh or components), or a null label on failure.
// `bake` is the transform, applied after the object's own coordinates, that has to be baked in the
// geometry: identity gives the shared prototype of the object, anything else a dedicated copy of
// the whole sub-tree (needed when a transform can't be expressed as a location, see isRigid())
TDF_Label Lib3mfReader::createObjectLabel(
        TransferContext& ctx, Lib3MF_uint32 objectId, const Lib3MF::sTransform& bake
    )
{
    const bool isBaked = !isIdentity(bake);
    if (!isBaked) {
        const auto it = ctx.prototypes.find(objectId);
        if (it != ctx.prototypes.cend())
            return it->second;
    }

    if (!ctx.resolving.insert(objectId).second) {
        this->messenger()->emitError("3MF components reference themselves, ignoring the cycle");
        return {};
    }

    auto resolveGuard = gsl::finally([&]{ ctx.resolving.erase(objectId); });

    const Lib3MF::PObject object = toObject(m_model->GetResourceByID(objectId));
    if (!object)
        return {};

    auto xcaf = ctx.xcaf;
    TDF_Label label;
    if (object->IsMeshObject()) {
        const auto mesh = m_model->GetMeshObjectByID(objectId);
        if (!mesh)
            return {};

        const TopoDS_Face face = createOccFaceMesh(mesh, bake, ctx.unitScale);
        if (face.IsNull())
            return {};

        label = xcaf->shapeTool()->NewShape();
        xcaf->shapeTool()->SetShape(label, face);
    }
    else if (object->IsComponentsObject()) {
        const auto componentsObject = m_model->GetComponentsObjectByID(objectId);
        if (!componentsObject)
            return {};

        label = xcaf->shapeTool()->NewShape(); // Empty compound, becomes an assembly with AddComponent()
        bool hasComponent = false;
        const Lib3MF_uint32 componentCount = componentsObject->GetComponentCount();
        for (Lib3MF_uint32 i = 0; i < componentCount; ++i) {
            const auto component = componentsObject->GetComponent(i);
            if (!component)
                continue;

            Lib3MF::sTransform componentTrsf = ctx.identity;
            if (component->HasTransform())
                componentTrsf = component->GetTransform();

            // Component space -> object space -> "bake" space
            const Lib3MF_uint32 childId = component->GetObjectResourceID();
            TDF_Label childLabel;
            TopLoc_Location childLocation;
            if (!isBaked && isRigid(componentTrsf)) {
                childLabel = this->createObjectLabel(ctx, childId, ctx.identity);
                childLocation = toLocation(componentTrsf, ctx.unitScale);
            }
            else {
                childLabel = this->createObjectLabel(ctx, childId, multiply(componentTrsf, bake));
            }

            if (childLabel.IsNull())
                continue;

            if (!xcaf->shapeTool()->AddComponent(label, childLabel, childLocation).IsNull())
                hasComponent = true;
        }

        if (!hasComponent) {
            xcaf->shapeTool()->RemoveShape(label);
            return {};
        }
    }
    else {
        return {};
    }

    std::string name = object->GetName();
    if (name.empty())
        name = m_baseFilename.string();

    TDataStd_Name::Set(label, to_OccExtString(name));

    if (!isBaked)
        ctx.prototypes.emplace(objectId, label);

    return label;
}

void Lib3mfReader::applyObjectAppearance(
        TransferContext& ctx, TDF_Label label, const Lib3MF::PMeshObject& mesh
    )
{
#if 0
    const std::optional<ObjectProperty> property = getMeshObjectProperty(mesh);
    if (!property.has_value())
        return;

    auto xcaf = ctx.xcaf;
    const auto propertyType = m_model->GetPropertyTypeByID(property->resourceId);
    if (propertyType == Lib3MF::ePropertyType::Colors) {
        const auto group = m_model->GetColorGroupByID(property->resourceId);
        if (!group)
            return;

        const Quantity_ColorRGBA color = toOccColor(group->GetColor(property->propertyId));
        xcaf->colorTool()->SetColor(label, color, XCAFDoc_ColorSurf);
    }
    else if (propertyType == Lib3MF::ePropertyType::BaseMaterial) {
        const auto group = m_model->GetBaseMaterialGroupByID(property->resourceId);
        if (!group)
            return;

        const Quantity_ColorRGBA color = toOccColor(group->GetDisplayColor(property->propertyId));

        const std::string name = group->GetName(property->propertyId);

        const TDF_Label materialLabel = createBaseMaterial(ctx, *property, name, color);

        if (!materialLabel.IsNull())
            xcaf->visMaterialTool()->SetShapeMaterial(label, materialLabel);
    }
    else if (propertyType == Lib3MF::ePropertyType::TexCoord) {
        const auto group = m_model->GetTexture2DGroupByID(property->resourceId);
        if (!group)
            return;

        // The texture material is created using the corresponding
        // Texture2D resource and cached by its resource ID
        const TDF_Label materialLabel = createTextureMaterial(ctx, property, group);
        if (!materialLabel.IsNull())
            xcaf->visMaterialTool()->SetShapeMaterial(label, materialLabel);
    }
#endif
}

TDF_Label Lib3mfReader::createBaseMaterial(
        TransferContext& ctx,
        const ObjectProperty& objProp,
        const std::string& name,
        const Quantity_ColorRGBA& color
    )
{
    return {};
#if 0
    const auto it = ctx.materials.find(objProp.resourceId);
    if (it != ctx.materials.end())
        return it->second;

    auto material = makeOccHandle<XCAFDoc_VisMaterial>();

    XCAFDoc_VisMaterialPBR pbr;
    pbr.BaseColor = color;
    pbr.Metallic = 0.f;
    pbr.Roughness = 0.8f;

    material->SetPbrMaterial(pbr);

    const TDF_Label label = ctx.xcaf->visMaterialTool()->AddMaterial(material, to_OccAsciiString(name));
    if (!label.IsNull()) {
        const auto key = std::make_pair(objProp.resourceId, objProp.propertyId);
        ctx.materials.emplace(key, label);
    }

    return label;
#endif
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
