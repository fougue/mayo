/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "io_lib3mf.h"
#include "io_lib3mf_reader.h"

#include <fmt/format.h>

namespace Mayo::IO {

gsl::span<const Format> Lib3mfFactoryReader::formats() const
{
    static const Format array[] = { Format_3MF };
    return array;
}

std::unique_ptr<Reader> Lib3mfFactoryReader::create(Format format) const
{
    if (format == Format_3MF)
        return std::make_unique<Lib3mfReader>();
    else
        return {};

}

std::unique_ptr<PropertyGroup> Lib3mfFactoryReader::createProperties(
        Format format, PropertyGroup* parentGroup
    ) const
{
    if (format == Format_3MF)
        return Lib3mfReader::createProperties(parentGroup);
    else
        return {};
}

Lib3MF::PWrapper lib3mfWrapper(); // Defined in io_lib3mf_reader.cpp

std::string_view Lib3mf::strVersion()
{
    static std::string str;
    if (str.empty()) {
        Lib3MF_uint32 major, minor, patch;
        lib3mfWrapper()->GetLibraryVersion(major, minor, patch);
        str = fmt::format("{0}.{1}.{2}", major, minor, patch);
    }

    return str;
}

std::string_view Lib3mf::strVersionDetails()
{
    static std::string str;
    if (str.empty()) {
        std::string prereleaseInfo;
        if (lib3mfWrapper()->GetPrereleaseInformation(prereleaseInfo))
            str += prereleaseInfo;

        std::string buildInfo;
        if (lib3mfWrapper()->GetBuildInformation(buildInfo))
            str += (!str.empty() ? " " : "") + buildInfo;
    }

    return str;
}

} // namespace Mayo::IO
