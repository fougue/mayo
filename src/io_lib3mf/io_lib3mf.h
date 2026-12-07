/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/io_reader.h"
#include <common/mayo_config.h>

namespace Mayo::IO {

// Provides factory to create Lib3mfReader objects
class Lib3mfFactoryReader : public FactoryReader {
public:
    gsl::span<const Format> formats() const override;
    std::unique_ptr<Reader> create(Format format) const override;
    std::unique_ptr<PropertyGroup> createProperties(Format format, PropertyGroup* parentGroup) const override;

    static std::unique_ptr<FactoryReader> create() {
#ifdef MAYO_HAVE_LIB3MF
        return std::make_unique<Lib3mfFactoryReader>();
#else
        return {};
#endif
    }
};

struct Lib3mf {
    static std::string_view strName() { return "lib3mf"; }
#ifdef MAYO_HAVE_LIB3MF
    static std::string_view strVersion();
    static std::string_view strVersionDetails();
#else
    static std::string_view strVersion() { return {}; }
    static std::string_view strVersionDetails() { return {}; }
#endif
};

} // namespace Mayo::IO