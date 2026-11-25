// The inventory's preview of the selected item shows the new mesh with the menu still open.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result menuPreview(Run&)
{
    invoke("console player.additem " + std::string(Forms::IRON_SHIELD) + " 1");
    invoke("menu open|InventoryMenu");
    sleep(2);
    const Finally cleanup {[] { invoke("menu close|InventoryMenu"); }};
    // A menu opened by a script has no item selected; the preview is set to show the shield, as a selection does.
    invoke("showpreview " + std::string(Forms::IRON_SHIELD));
    sleep(1);
    const auto preview = probe("preview");
    std::string path;
    for (const auto& line : lines(preview)) {
        if (const auto match = groups(line, R"(^\s+item [0-9A-F]{8} model (\S.+?\.nif) 3D)"); !match.empty()) {
            path = meshPath(match[1]);
        }
    }
    if (path.empty()) {
        return skip("the inventory shows no item preview: " + preview);
    }
    auto result = swap({path}, "preview", {.shows = showsIceMesh});
    result.detail = path + ": " + result.detail;
    return result;
}

}
// NOLINTEND
