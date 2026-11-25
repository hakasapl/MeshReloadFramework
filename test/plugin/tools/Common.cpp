// Shared by the other components: the output file, text, form IDs, 3D fingerprints and the console.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

namespace {

std::mutex s_outMutex;

}

std::filesystem::path s_folder; // SKSE's log folder + MRFTest, set at load.

const std::filesystem::path& folder() { return s_folder; }

void out(const std::string& line)
{
    const std::scoped_lock lock(s_outMutex);
    std::ofstream file(folder() / "results.txt", std::ios::app);
    file << line << '\n';
}

std::string lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    std::ranges::replace(text, '/', '\\');
    return text;
}

std::string name(const RE::NiAVObject* object)
{
    return object == nullptr ? "null" : std::format("{:p}'{}'", static_cast<const void*>(object), object->name.c_str());
}

std::string fingerprint(RE::NiAVObject* root)
{
    if (root == nullptr) {
        return "null";
    }
    std::size_t nodes = 0;
    std::size_t geometries = 0;
    std::vector<std::string> names;
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        if (auto* const node = object->AsNode()) {
            nodes++;
            auto& children = node->GetChildren();
            for (std::uint16_t i = children.capacity(); i-- > 0;) {
                if (children[i]) {
                    pending.push_back(children[i].get());
                }
            }
        } else if (object->AsGeometry() != nullptr) {
            geometries++;
            if (names.size() < 5) {
                names.emplace_back(object->name.c_str());
            }
        }
    }
    std::string text = std::format("{} nodes={} geoms={} [", name(root), nodes, geometries);
    for (const auto& entry : names) {
        text += entry + ";";
    }
    return text + "]";
}

RE::NiAVObject* loadedModel(const std::string& path)
{
    using Fn = bool (*)(const char*, RE::NiPointer<RE::NiNode>*);
    static const REL::Relocation<Fn> fn {REL::RelocationID(74042, 75784)};
    RE::NiPointer<RE::NiNode> model;
    std::ignore = fn(lower(path).c_str(), &model);
    return model.get();
}

std::uint32_t parseID(const std::string& text) { return static_cast<std::uint32_t>(std::stoul(text, nullptr, 16)); }

bool contains(RE::NiAVObject* root, const RE::NiAVObject* target)
{
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        if (object == target) {
            return true;
        }
        if (auto* const node = object ? object->AsNode() : nullptr) {
            auto& children = node->GetChildren();
            for (std::uint16_t i = 0; i < children.capacity(); i++) {
                if (children[i]) {
                    pending.push_back(children[i].get());
                }
            }
        }
    }
    return false;
}

std::string children(RE::NiAVObject* object)
{
    auto* const node = object ? object->AsNode() : nullptr;
    if (node == nullptr) {
        return "[]";
    }
    std::string text = "[";
    for (auto& child : node->GetChildren()) {
        if (child) {
            text += name(child.get()) + ";";
        }
    }
    return text + "]";
}

std::vector<std::string> split(const std::string& text)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        const auto bar = text.find('|', start);
        parts.push_back(text.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        if (bar == std::string::npos) {
            return parts;
        }
        start = bar + 1;
    }
}

// Objects in a reference's third- and first-person 3D whose name holds a text (any case); with no reference, every
// loaded reference whose 3D has one.
std::size_t countNamed(RE::NiAVObject* root, const std::string& needle)
{
    std::size_t count = 0;
    std::vector<RE::NiAVObject*> pending;
    if (root != nullptr) {
        pending.push_back(root);
    }
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        if (lower(object->name.c_str()).find(needle) != std::string::npos) {
            count++;
        }
        if (auto* const node = object->AsNode()) {
            for (auto& child : node->GetChildren()) {
                if (child) {
                    pending.push_back(child.get());
                }
            }
        }
    }
    return count;
}

void console(const std::string& command)
{
    auto* const factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::Script>();
    auto* const script = factory ? factory->Create() : nullptr;
    if (script == nullptr) {
        return;
    }
    script->SetCommand(command);
    script->CompileAndRun(RE::PlayerCharacter::GetSingleton());
    delete script;
}

}
// NOLINTEND
