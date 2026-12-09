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

struct RWMesh_NodeAttributes;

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

    TopoDS_Shape createObjectShape(
        TransferContext& ctx, Lib3MF_uint32 objectId, const Lib3MF::sTransform& bake
    );

    static TopoDS_Face createOccFaceMesh(
        const Lib3MF::PMeshObject& mesh, const Lib3MF::sTransform& transform, double unitScale
    );

    static void applyMeshObjectStyle(
        RWMesh_NodeAttributes& attrs, const Lib3MF::PModel& model, const Lib3MF::PMeshObject& mesh
    );

    FilePath m_baseFilename;
    Lib3MF::PModel m_model;
};

} // namespace Mayo::IO