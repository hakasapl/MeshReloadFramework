// The framework's API as a mod uses it: its exports, its papyrus script, its done callback and mod
// events, and the test plugin as a watch provider.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

namespace {

// The framework's script, called through the VM as a script calls it. The VM answers a frame or more later, so a call
// leaves "pending" for its function and the answer replaces it; "probe papyrus <function>" reads it.
constexpr const char* FRAMEWORK_SCRIPT = "MeshReloadFramework";

std::mutex s_papyrusMutex;
std::map<std::string, std::string> s_papyrusResults;

void setPapyrusResult(const std::string& function, const std::string& text)
{
    const std::scoped_lock lock(s_papyrusMutex);
    s_papyrusResults[function] = function + " " + text;
}

std::string papyrusValue(const RE::BSScript::Variable& value)
{
    if (value.IsBool()) {
        return value.GetBool() ? "true" : "false";
    }
    if (value.IsString()) {
        return std::string(value.GetString());
    }
    if (value.IsObject() && !value.IsNoneObject()) {
        const auto* const form = value.Unpack<RE::TESForm*>();
        return form ? std::format("{:08X}", form->GetFormID()) : "none";
    }
    return "none";
}

class PapyrusResult final : public RE::BSScript::IStackCallbackFunctor {
public:
    explicit PapyrusResult(std::string function) : m_function(std::move(function)) {}

    void operator()(RE::BSScript::Variable result) override
    {
        if (!result.IsArray()) {
            setPapyrusResult(m_function, papyrusValue(result));
            return;
        }
        const auto array = result.GetArray();
        const std::uint32_t size = array ? array->size() : 0;
        std::string text = "returned";
        for (std::uint32_t i = 0; i < size; ++i) {
            text += "\n  " + papyrusValue((*array)[i]);
        }
        setPapyrusResult(m_function, text + std::format("\n  total {}", size));
    }

    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

private:
    std::string m_function;
};

bool isFrameworkScriptLoaded()
{
    auto* const vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
    return vm != nullptr && vm->GetScriptObjectType(FRAMEWORK_SCRIPT, type) && type;
}

class ModEventSink final : public RE::BSTEventSink<SKSE::ModCallbackEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* event, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
    {
        if (event != nullptr && std::string_view(event->eventName.c_str()).starts_with("MRF_")) {
            const std::scoped_lock lock(s_doneMutex);
            s_modEvents.push_back(std::format("{}|{}|{:08X}", event->eventName.c_str(), event->strArg.c_str(),
                                              event->sender ? event->sender->GetFormID() : 0));
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

void provideUnwatch(const char* path, void*)
{
    const std::scoped_lock lock(s_providerMutex);
    s_provided.erase(lower(path));
}

}

// What the framework reports, filtered by a substring.
std::string probeLoaded(const std::string& filter)
{
    static const auto forEach = reinterpret_cast<MRF_ForEachLoadedModelFn>(
        GetProcAddress(GetModuleHandleW(L"MeshReloadFramework.dll"), "MRF_ForEachLoadedModel"));
    if (forEach == nullptr) {
        return "no framework";
    }
    struct Context {
        std::string filter;
        std::string text;
        std::size_t count = 0;
    } context {lower(filter), "loaded"};
    forEach(
        [](const MRF_LoadedModel& model, void* raw) {
            auto& ctx = *static_cast<Context*>(raw);
            ctx.count++;
            if (std::string(model.path).find(ctx.filter) != std::string::npos) {
                ctx.text += std::format("\n  {} form {:08X} counterpart {}", model.path, model.formID, model.isWeightCounterpart);
            }
        },
        &context);
    return context.text + std::format("\n  total {}", context.count);
}

std::string callPapyrus(const std::string& function, const std::string& argument)
{
    if (!isFrameworkScriptLoaded()) {
        return "no script: MeshReloadFramework.pex is not in Data\\Scripts";
    }
    RE::BSScript::IFunctionArguments* args = nullptr;
    if (function == "MRF_ReloadMesh" || function == "MRF_GetLoadedModels" || function == "MRF_GetLoadedModelForms"
        || function == "MRF_WatchMesh" || function == "MRF_UnwatchMesh") {
        args = RE::MakeFunctionArguments(std::string(argument));
    } else if (function == "MRF_ReloadReference" || function == "MRF_WatchReference" || function == "MRF_UnwatchReference") {
        args = RE::MakeFunctionArguments(RE::TESForm::LookupByID<RE::TESObjectREFR>(parseID(argument)));
    } else if (function == "MRF_ReloadBase" || function == "MRF_WatchBase" || function == "MRF_UnwatchBase") {
        args = RE::MakeFunctionArguments(RE::TESForm::LookupByID(parseID(argument)));
    } else {
        return "unknown function " + function;
    }

    setPapyrusResult(function, "pending");
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(new PapyrusResult(function));
    if (!RE::BSScript::Internal::VirtualMachine::GetSingleton()->DispatchStaticCall(FRAMEWORK_SCRIPT, function.c_str(), args, callback)) {
        setPapyrusResult(function, "not dispatched");
        return std::format("{}.{}({}) not dispatched", FRAMEWORK_SCRIPT, function, argument);
    }
    return std::format("{}.{}({}) dispatched", FRAMEWORK_SCRIPT, function, argument);
}

// The player's follower through the vanilla follower quest, as the dialogue's script fragments recruit and dismiss one
// (DialogueFollowerScript on DialogueFollower).
std::string recruitFollower(std::uint32_t id)
{
    auto* const quest = RE::TESForm::LookupByID<RE::TESQuest>(0x000750BA);
    auto* const actor = id != 0 ? RE::TESForm::LookupByID<RE::Actor>(id) : nullptr;
    auto* const vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    auto* const policy = vm != nullptr ? vm->GetObjectHandlePolicy() : nullptr;
    if (quest == nullptr || policy == nullptr || (id != 0 && actor == nullptr)) {
        return "recruit: no follower quest or actor";
    }
    const auto handle = policy->GetHandleForObject(quest->GetFormType(), quest);
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
    auto* const args = actor != nullptr ? RE::MakeFunctionArguments(static_cast<RE::TESObjectREFR*>(actor))
                                        : RE::MakeFunctionArguments(std::int32_t {0}, std::int32_t {0});
    const bool isDispatched = vm->DispatchMethodCall(handle, "DialogueFollowerScript", actor != nullptr ? "SetFollower" : "DismissFollower", args, callback);
    return std::format("{} {:08X} quest running {} dispatched {}", actor != nullptr ? "recruit" : "dismiss", id, quest->IsRunning(), isDispatched);
}

std::string probePapyrus(const std::string& function)
{
    if (!isFrameworkScriptLoaded()) {
        return "papyrus no script";
    }
    if (function.empty()) {
        return "papyrus script loaded";
    }
    const std::scoped_lock lock(s_papyrusMutex);
    const auto found = s_papyrusResults.find(function);
    return found != s_papyrusResults.end() ? found->second : "papyrus script loaded, " + function + " not called";
}

// What the framework's done callback and its mod events reported since the last "donereset", in order.
std::mutex s_doneMutex;
std::vector<std::string> s_done;
std::vector<std::string> s_modEvents;

void recordDone(const MRF_ReloadDone& done, void*)
{
    const std::scoped_lock lock(s_doneMutex);
    for (std::uint32_t i = 0; i < done.pathCount; ++i) {
        s_done.push_back(std::string("path ") + done.paths[i]);
    }
    for (std::uint32_t i = 0; i < done.referenceCount; ++i) {
        s_done.push_back(std::format("reference {:08X}", done.references[i]));
    }
    for (std::uint32_t i = 0; i < done.baseCount; ++i) {
        s_done.push_back(std::format("base {:08X}", done.bases[i]));
    }
}

// The test plugin as a watch provider, as a runtime patcher would be: it takes the watches of the paths "provide" lists,
// which it serves, and declines the rest. "servechange" serves a path new bytes and tells MRF, as the patcher would once
// it rebuilt a stream. "listen" has MRF_WatchFile report a file's changes.
std::mutex s_providerMutex;
std::unordered_set<std::string> s_providing; // Paths "provide" lists.
std::unordered_set<std::string> s_provided; // Paths MRF asked it to watch and it took, until MRF lets go of them.
std::vector<std::string> s_changes; // Files MRF_WatchFile reported, in order.

bool provideWatch(const char* path, void*)
{
    const std::scoped_lock lock(s_providerMutex);
    if (!s_providing.contains(lower(path))) {
        return false;
    }
    s_provided.insert(lower(path));
    return true;
}

void recordChange(const char* path, void*)
{
    const std::scoped_lock lock(s_providerMutex);
    s_changes.emplace_back(path);
}

bool registerProvider()
{
    const auto fn = frameworkExport<MRF_RegisterWatchProviderFn>("MRF_RegisterWatchProvider");
    return fn && fn(provideWatch, provideUnwatch, nullptr);
}

std::string probeProvider(const std::unordered_set<std::string>& paths, const char* name)
{
    const std::scoped_lock lock(s_providerMutex);
    std::vector<std::string> sorted(paths.begin(), paths.end());
    std::ranges::sort(sorted);
    std::string text = name;
    for (const auto& path : sorted) {
        text += "\n  " + path;
    }
    return text;
}

std::string probeChanges()
{
    const std::scoped_lock lock(s_providerMutex);
    std::string text = "changes";
    for (const auto& path : s_changes) {
        text += "\n  " + path;
    }
    return text + std::format("\n  total {}", s_changes.size());
}

void listenForDone()
{
    if (const auto fn = frameworkExport<MRF_RegisterReloadDoneCallbackFn>("MRF_RegisterReloadDoneCallback")) {
        fn(recordDone, nullptr);
    }
    static ModEventSink sink;
    if (auto* const source = SKSE::GetModCallbackEventSource()) {
        source->AddEventSink(&sink);
    }
    std::ignore = registerProvider();
}

std::string probeRecorded(const char* name, const std::vector<std::string>& lines, const std::string& filter)
{
    const std::scoped_lock lock(s_doneMutex);
    std::string text = name;
    for (const auto& line : lines) {
        if (lower(line).find(lower(filter)) != std::string::npos) {
            text += "\n  " + line;
        }
    }
    return text + std::format("\n  total {}", lines.size());
}

}
// NOLINTEND
