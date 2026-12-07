/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/io_reader.h"
#include "../base/property.h"

#include <TopoDS_Face.hxx>

#include <lib3mf_implicit.hpp>
#include <optional>
#include <memory>

class Quantity_ColorRGBA;

namespace Mayo::IO {

// Reader for 3MF files using lib3mf
class Lib3mfReader : public Reader {
public:
    bool readFile(const FilePath& filepath, TaskProgress* progress) override;

    NCollection_Sequence<TDF_Label> transfer(DocumentPtr doc, TaskProgress* progress) override;

    void applyProperties(const PropertyGroup*) override {}

    static std::unique_ptr<PropertyGroup> createProperties(PropertyGroup*) { return {}; }

private:
    struct TransferContext;

    struct ObjectProperty {
        Lib3MF_uint32 resourceId = 0;
        Lib3MF_uint32 propertyId = 0;
    };

    static std::optional<ObjectProperty> getMeshObjectProperty(const Lib3MF::PMeshObject& mesh);

    TDF_Label createObjectLabel(
        TransferContext& ctx, Lib3MF_uint32 objectId, const Lib3MF::sTransform& bake
    );

    void applyObjectAppearance(
        TransferContext& ctx, TDF_Label label, const Lib3MF::PMeshObject& mesh
    );

    static TDF_Label createBaseMaterial(
        TransferContext& ctx, const ObjectProperty& objProp,  const std::string& name, const Quantity_ColorRGBA& color
    );

    static TopoDS_Face createOccFaceMesh(
        const Lib3MF::PMeshObject& mesh, const Lib3MF::sTransform& transform, double unitScale
    );

    FilePath m_baseFilename;
    Lib3MF::PModel m_model;
};

} // namespace Mayo::IO