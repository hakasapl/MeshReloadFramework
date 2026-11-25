// The engine names Meshes\Creatures\Rat\mange.NIF only to spare it the NIF loader's old skin warning (1.7.99
// 0x140F0D4B0): a skeever does not load it, even with a file at the path.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result skeeverMange(Run&)
{
    if (has(probe("held meshes\\sky\\stars.nif"), "AE only")) {
        return skip("the held probe is AE only");
    }

    std::optional<Form> skeever;
    for (auto& form : forms("NPC_", "skeever")) {
        if (equalsIgnoreCase(form.name, "Skeever")) {
            skeever = form;
            break;
        }
    }
    if (!skeever) {
        return skip("no skeever form");
    }
    const std::string mange = "meshes\\creatures\\rat\\mange.nif";
    std::optional<ActorInfo> placed;
    bool isAiOff = false;
    const Finally cleanup {[&] {
        std::vector<std::string> commands {"restore " + mange};
        if (isAiOff) {
            commands.push_back("console tcai"); // A toggle: back on only if the case turned it off.
        }
        if (placed) {
            commands.push_back("console " + placed->id + ".disable");
        }
        invoke(commands);
    }};
    const auto served = invoke("servenew " + mange + "|" + REPLACEMENT);
    if (has(served, "cannot")) {
        return skip("could not serve " + mange + ": " + served);
    }
    invoke("console tcai");
    isAiOff = true;
    placed = placeActor(skeever->id, 4);
    if (!placed) {
        return skip("the skeever did not appear");
    }
    const auto held = probe("held " + mange);
    if (!has(held, "not loaded$")) {
        return fail("the skeever loaded " + mange + ": " + held);
    }
    return pass("a skeever placed with a file at " + mange + ", and nothing loaded it");
}

}
// NOLINTEND
