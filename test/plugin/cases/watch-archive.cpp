// A mesh only an archive has is not watched, nor one a loose file written since the game started covers: the archive's
// file outranks it. Nor is a reference whose meshes are all in archives.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchArchive(Run&)
{
    const auto found = unservedStatic();
    if (!found) {
        return skip("no static nearby whose mesh was not served and has no loose file");
    }
    const auto& path = found->path;
    const auto copy = (commandFolder() / "watch-original.nif").string();
    std::string archiveOnly;
    std::string references;
    std::string covered;
    {
        const Finally cleanup {[&] { invoke("removeloose " + path); }};
        archiveOnly = invoke({"watch " + path, "unwatch " + path});
        references = invoke({"watchref " + found->id, "unwatchref " + found->id});
        covered = invoke({"dump " + path + "|" + copy, "writeloose " + path + "|" + copy, "watch " + path, "unwatch " + path});
    }
    for (const auto* text : {&archiveOnly, &references, &covered}) {
        if (!has(*text, R"(MRF_Watch\w+\(.+\) = false)") || !has(*text, R"(MRF_Unwatch\w+\(.+\) = false)")) {
            return fail(*text);
        }
    }
    return pass(path + " is in an archive: not watched, with or without a loose file written since, nor " + found->id);
}

}
// NOLINTEND
