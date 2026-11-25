// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>

namespace MRFTest::Harness {

namespace {

    const std::regex& compiled(const std::string& pattern, bool ignoreCase)
    {
        static std::mutex mutex;
        static std::unordered_map<std::string, std::regex> cache[2];
        const std::scoped_lock lock(mutex);
        auto& map = cache[ignoreCase ? 1 : 0];
        if (const auto found = map.find(pattern); found != map.end()) {
            return found->second;
        }
        auto flags = std::regex::ECMAScript;
        if (ignoreCase) {
            flags |= std::regex::icase;
        }
        return map.emplace(pattern, std::regex(pattern, flags)).first->second;
    }

    std::mutex s_logMutex;

    // What the cases sent and got, for reading a run back.
    void logRun(const std::string& text)
    {
        const std::scoped_lock lock(s_logMutex);
        std::ofstream file(commandFolder() / "run.log", std::ios::app);
        file << text << '\n';
    }

    std::vector<std::string> split(const std::string& text, char separator)
    {
        std::vector<std::string> parts;
        std::string part;
        std::istringstream stream(text);
        while (std::getline(stream, part, separator)) {
            parts.push_back(part);
        }
        return parts;
    }

    std::string replaceAll(std::string text, const std::string& from, const std::string& to)
    {
        for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
            text.replace(at, from.size(), to);
        }
        return text;
    }

    std::filesystem::path logPath()
    {
        const auto folder = SKSE::log::log_directory();
        return (folder ? *folder : std::filesystem::path()) / "MeshReloadFramework.log";
    }

    std::vector<std::string> readLog()
    {
        std::vector<std::string> result;
        std::ifstream file(logPath());
        for (std::string line; std::getline(file, line);) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            result.push_back(line);
        }
        return result;
    }

    std::string withIds(std::string line, const std::string& path, const Reference& subject)
    {
        line = replaceAll(std::move(line), "{path}", path);
        line = replaceAll(std::move(line), "{id}", subject.id);
        return replaceAll(std::move(line), "{base}", subject.base);
    }

    std::string parentOf(const std::string& path)
    {
        const auto at = path.find_last_of('\\');
        return at == std::string::npos ? std::string() : path.substr(0, at);
    }

    std::string leafOf(const std::string& path)
    {
        const auto at = path.find_last_of('\\');
        return at == std::string::npos ? path : path.substr(at + 1);
    }

}

// ------------------------------------------------------------------------------------------------------------ channel

std::string invoke(const std::vector<std::string>& lines, double timeoutSeconds)
{
    if (lines.empty()) {
        return {};
    }
    auto promise = std::make_shared<std::promise<std::string>>();
    auto future = promise->get_future();
    SKSE::GetTaskInterface()->AddTask([lines, promise] {
        std::string text;
        for (const auto& line : lines) {
            std::string result;
            try {
                result = runLine(line);
            } catch (const std::exception& exception) {
                result = std::string("exception ") + exception.what();
            }
            if (!text.empty()) {
                text += '\n';
            }
            text += "> " + line + "\n" + result;
        }
        promise->set_value(text);
    });
    if (future.wait_for(std::chrono::duration<double>(timeoutSeconds)) != std::future_status::ready) {
        throw CaseError(std::format("No answer to '{}' within {} s", lines.front(), timeoutSeconds));
    }
    auto text = future.get();
    logRun(text);
    return trim(text);
}

std::string invoke(std::initializer_list<std::string> lines, double timeoutSeconds)
{
    return invoke(std::vector<std::string>(lines), timeoutSeconds);
}

std::string invoke(const std::string& line, double timeoutSeconds) { return invoke(std::vector<std::string> {line}, timeoutSeconds); }

std::string probe(const std::string& what)
{
    std::vector<std::string> kept;
    for (auto& line : split(invoke("probe " + what), '\n')) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty() && !line.starts_with("> ")) {
            kept.push_back(line);
        }
    }
    return join(kept, "\n");
}

std::vector<std::string> probeLines(const std::string& what) { return lines(probe(what)); }

std::optional<std::string> waitProbe(const std::string& what, const TextTest& until, double timeoutSeconds)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(timeoutSeconds);
    do {
        auto text = probe(what);
        if (until(text)) {
            return text;
        }
        sleep(0.4);
    } while (std::chrono::steady_clock::now() < deadline);
    return std::nullopt;
}

void sleep(double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }

// ------------------------------------------------------------------------------------------------------------ text

bool has(const std::string& text, const std::string& pattern) { return std::regex_search(text, compiled(pattern, true)); }

bool hasCase(const std::string& text, const std::string& pattern) { return std::regex_search(text, compiled(pattern, false)); }

std::vector<std::string> groups(const std::string& text, const std::string& pattern)
{
    std::smatch match;
    if (!std::regex_search(text, match, compiled(pattern, true))) {
        return {};
    }
    std::vector<std::string> result;
    for (const auto& group : match) {
        result.push_back(group.str());
    }
    return result;
}

std::vector<std::string> allGroups(const std::string& text, const std::string& pattern)
{
    std::vector<std::string> result;
    const auto& regex = compiled(pattern, true);
    for (auto it = std::sregex_iterator(text.begin(), text.end(), regex); it != std::sregex_iterator(); ++it) {
        result.push_back(it->size() > 1 ? (*it)[1].str() : (*it)[0].str());
    }
    return result;
}

std::vector<std::string> lines(const std::string& text)
{
    std::vector<std::string> result;
    for (auto& line : split(text, '\n')) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            result.push_back(line);
        }
    }
    return result;
}

bool hasLine(const std::string& text, const std::string& line)
{
    for (const auto& each : split(text, '\n')) {
        if (equalsIgnoreCase(trim(each), line)) {
            return true;
        }
    }
    return false;
}

std::string join(const std::vector<std::string>& parts, const std::string& separator)
{
    std::string text;
    for (std::size_t i = 0; i < parts.size(); i++) {
        if (i != 0) {
            text += separator;
        }
        text += parts[i];
    }
    return text;
}

std::string lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return text;
}

std::string upper(std::string text)
{
    std::ranges::transform(text, text.begin(), [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
    return text;
}

std::string number(double value, int digits)
{
    const double scale = std::pow(10.0, digits);
    const double rounded = std::round(value * scale) / scale;
    return std::format("{}", rounded == 0 ? 0.0 : rounded);
}

bool anyMatch(const std::vector<std::string>& list, const std::string& pattern)
{
    return std::ranges::any_of(list, [&](const std::string& line) { return has(line, pattern); });
}

bool containsLine(const std::vector<std::string>& list, const std::string& line)
{
    return std::ranges::any_of(list, [&](const std::string& each) { return equalsIgnoreCase(each, line); });
}

std::string trim(const std::string& text)
{
    const auto begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const auto end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

std::string firstLine(const std::string& text) { return split(text, '\n').empty() ? std::string() : trim(split(text, '\n').front()); }

bool contains(const std::string& text, const std::string& part) { return lower(text).find(lower(part)) != std::string::npos; }

bool equalsIgnoreCase(const std::string& left, const std::string& right) { return lower(left) == lower(right); }

std::string escape(const std::string& literal)
{
    static const std::string special = R"(\^$.|?*+()[]{})";
    std::string result;
    for (const char c : literal) {
        if (special.find(c) != std::string::npos) {
            result += '\\';
        }
        result += c;
    }
    return result;
}

std::string content(const std::string& text)
{
    auto stripped = std::regex_replace(text, std::regex("0x[0-9a-fA-F]+"), "");
    stripped = std::regex_replace(stripped, std::regex("[0-9a-fA-F]{12,16}"), "");
    auto parts = split(stripped, '\n');
    std::ranges::sort(parts, [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return join(parts, "\n");
}

std::string meshPath(const std::string& model)
{
    auto path = lower(model);
    std::ranges::replace(path, '/', '\\');
    if (path.starts_with("data\\")) {
        path = path.substr(5);
    }
    if (!path.starts_with("meshes\\")) {
        path = "meshes\\" + path;
    }
    return path;
}

std::string recordPath(const std::string& path) { return path.starts_with("meshes\\") ? path.substr(7) : path; }

std::vector<std::string> weightPaths(const std::string& path)
{
    const auto match = groups(path, R"(^(.*)_[01]\.nif$)");
    if (!match.empty()) {
        return {match[1] + "_0.nif", match[1] + "_1.nif"};
    }
    return {path};
}

// ------------------------------------------------------------------------------------------------------------ log

std::size_t logCount() { return readLog().size(); }

std::vector<std::string> logLines(std::size_t after)
{
    auto all = readLog();
    return after >= all.size() ? std::vector<std::string> {} : std::vector<std::string>(all.begin() + static_cast<std::ptrdiff_t>(after), all.end());
}

std::vector<std::string> consoleLines(std::size_t after)
{
    std::vector<std::string> result;
    for (const auto& line : logLines(after)) {
        if (const auto at = line.find("Console: mrf: "); at != std::string::npos) {
            result.push_back(line.substr(at + 9));
        }
    }
    return result;
}

std::optional<std::string> retiredLine(std::size_t after, const std::vector<std::string>& paths)
{
    for (const auto& line : logLines(after)) {
        if (!has(line, "does not reach")) {
            continue;
        }
        for (const auto& path : paths) {
            if (contains(line, path)) {
                return line;
            }
        }
    }
    return std::nullopt;
}

// ------------------------------------------------------------------------------------------------------------ swaps

std::string serve(const std::vector<std::string>& paths, const std::string& source, const std::vector<std::string>& reload,
                  const SourceMap& sources)
{
    std::vector<std::string> commands;
    for (const auto& path : paths) {
        const auto found = sources.find(path);
        const auto& from = found != sources.end() ? found->second : source;
        commands.push_back(from.starts_with("file:") ? std::format("servefile {}|{}", path, from.substr(5)) : std::format("serve {}|{}", path, from));
    }
    if (reload.empty()) {
        for (const auto& path : paths) {
            commands.push_back("mesh " + path);
        }
    } else {
        commands.insert(commands.end(), reload.begin(), reload.end());
    }
    auto text = invoke(commands);
    if (has(text, "cannot read")) {
        throw CaseError("Serving failed: " + text);
    }
    return text;
}

std::string restore(const std::vector<std::string>& paths, const std::vector<std::string>& reload)
{
    std::vector<std::string> commands;
    for (const auto& path : paths) {
        commands.push_back("restore " + path);
    }
    if (reload.empty()) {
        for (const auto& path : paths) {
            commands.push_back("mesh " + path);
        }
    } else {
        commands.insert(commands.end(), reload.begin(), reload.end());
    }
    return invoke(commands);
}

bool showsReplacement(const std::string& text) { return has(text, "IceMesh") || has(text, "(3rd|1st) [1-9]"); }

bool showsIceMesh(const std::string& text) { return hasCase(text, "IceMesh"); }

Result swap(const std::vector<std::string>& paths, const std::string& what, const SwapOptions& options)
{
    const auto& shows = options.shows;
    const auto before = probe(what);
    if (shows(before)) {
        return fail("the probe shows the replacement before the swap: " + before);
    }
    serve(paths, options.source, options.reload);
    const auto after = waitProbe(what, shows, options.timeoutSeconds);
    restore(paths, options.reload);
    const auto restored = waitProbe(what, [&](const std::string& text) { return !shows(text); }, options.timeoutSeconds);
    if (!after) {
        return fail("the reload did not show the replacement: " + probe(what));
    }
    if (!restored) {
        return fail("the replacement showed, but reloading the original did not bring it back");
    }
    return pass(join(paths, ", "));
}

Result change(const std::vector<std::string>& paths, const std::string& what, const ChangeOptions& options)
{
    if (options.source.empty() && options.sources.empty()) {
        throw CaseError("change() needs a source or a source map");
    }
    const auto key = [&](const std::string& text) { return options.comparePointers ? text : content(text); };
    const auto before = key(probe(what));
    serve(paths, options.source, options.reload, options.sources);
    const auto after = waitProbe(what, [&](const std::string& text) { return !equalsIgnoreCase(key(text), before); }, options.timeoutSeconds);
    restore(paths, options.reload);
    const auto restored = waitProbe(
        what,
        [&](const std::string& text) {
            return options.comparePointers ? !equalsIgnoreCase(text, after.value_or("")) : equalsIgnoreCase(key(text), before);
        },
        options.timeoutSeconds);
    if (!after) {
        return fail("the probe did not change: " + before);
    }
    if (!restored) {
        return fail("the probe changed, but did not come back after the restore: before " + before + " -- after the restore " + key(probe(what)));
    }
    return pass(join(paths, ", "));
}

// ------------------------------------------------------------------------------------------------------------ world

std::vector<Reference> findReferences(const std::string& filter, int radius, const std::string& exclude, int first)
{
    const bool isType = hasCase(filter, "^[A-Z_]{4}$");
    std::vector<Reference> found;
    for (const auto& row : probeLines(std::format("nearby {}|{}", radius, filter))) {
        if (!has(row, "^\\s+[0-9A-F]{8} ")) {
            continue;
        }
        // Six fields, the last the model path, which may hold spaces.
        std::vector<std::string> parts;
        auto rest = trim(row);
        while (parts.size() < 5) {
            const auto space = rest.find(' ');
            if (space == std::string::npos) {
                break;
            }
            parts.push_back(rest.substr(0, space));
            rest = rest.substr(space + 1);
        }
        parts.push_back(rest);
        if (parts.size() < 6 || parts[5].empty()) {
            continue;
        }
        if (isType && parts[1] != filter) {
            continue;
        }
        if (!exclude.empty() && has(parts[5], exclude)) {
            continue;
        }
        found.push_back({.id = parts[0], .type = parts[1], .base = parts[2], .distance = std::stod(parts[3].substr(2)),
                         .scale = std::stod(parts[4].substr(2)), .path = meshPath(parts[5])});
    }
    std::ranges::stable_sort(found, {}, &Reference::distance);
    if (found.size() > static_cast<std::size_t>(first)) {
        found.resize(static_cast<std::size_t>(first));
    }
    return found;
}

std::optional<Reference> findReference(const std::string& filter, int radius, const std::string& exclude)
{
    const auto found = findReferences(filter, radius, exclude, 1);
    return found.empty() ? std::nullopt : std::optional(found.front());
}

std::optional<Reference> unservedStatic()
{
    for (auto& reference : findReferences("STAT", 4096, SUBJECT_EXCLUDE, 40)) {
        if (has(probe("loose " + reference.path), " none$") && has(probe("served " + reference.path), " no$")) {
            return reference;
        }
    }
    return std::nullopt;
}

std::vector<std::string> directionalMaterialStatics()
{
    std::vector<std::string> ids;
    for (const auto& line : probeLines("material 8192")) {
        if (const auto match = groups(line, R"(^\s+([0-9A-F]{8}) )"); !match.empty()) {
            ids.push_back(match[1]);
        }
    }
    return ids;
}

namespace {

    // A row of the material probe: nine fields, the last the model path.
    std::optional<MaterialStatic> materialRow(bool isScaled, const std::string& base = "")
    {
        for (const auto& row : probeLines("material 8192")) {
            const bool isUnscaledRow = has(row, R"(scale 1\.00 )");
            const bool isScaledRow = has(row, R"(scale \d+\.\d\d )") && !isUnscaledRow;
            if (isScaled ? !isScaledRow : !isUnscaledRow) {
                continue;
            }
            std::vector<std::string> fields;
            auto rest = trim(row);
            while (fields.size() < 8) {
                const auto space = rest.find(' ');
                if (space == std::string::npos) {
                    break;
                }
                fields.push_back(rest.substr(0, space));
                rest = rest.substr(space + 1);
            }
            fields.push_back(rest);
            if (fields.size() < 9 || (!base.empty() && !equalsIgnoreCase(fields[2], base))) {
                continue;
            }
            return MaterialStatic {.id = fields[0], .path = meshPath(fields[8])};
        }
        return std::nullopt;
    }

}

std::optional<MaterialStatic> materialStatic(bool isScaled)
{
    if (auto found = materialRow(isScaled)) {
        return found;
    }
    std::string form;
    for (const auto& line : probeLines("materialforms")) {
        if (const auto match = groups(line, R"(^\s+([0-9A-F]{8}) material [0-9A-F]{8} \S)"); !match.empty()) {
            form = match[1];
            break;
        }
    }
    if (form.empty()) {
        return std::nullopt;
    }
    invoke("console player.placeatme " + form);
    sleep(2);
    auto placed = materialRow(false, form);
    if (placed && isScaled) {
        invoke("console " + placed->id + ".setscale 1.5");
        sleep(1);
        placed = materialRow(true, form);
    }
    if (placed) {
        placed->isPlaced = true;
    }
    return placed;
}

std::vector<Form> forms(const std::string& type, const std::string& filter)
{
    std::vector<Form> found;
    for (const auto& line : probeLines(std::format("forms {}|{}", type, filter))) {
        const auto match = groups(line, R"(^\s+([0-9A-F]{8}) \[(.*?)\] (.*)$)");
        if (!match.empty()) {
            found.push_back({.id = match[1], .name = match[2], .path = match[3].empty() ? std::string() : meshPath(match[3])});
        }
    }
    return found;
}

std::optional<Form> modelForm(const std::string& type, const std::string& filter, const std::string& exclude)
{
    for (auto& form : forms(type, filter)) {
        if (has(form.path, "\\.nif$") && (exclude.empty() || !has(form.path, exclude))) {
            return form;
        }
    }
    return std::nullopt;
}

std::string spareFormPath(const std::string& type, const std::string& filter, const std::string& notPath)
{
    for (const auto& form : forms(type, filter)) {
        if (!equalsIgnoreCase(form.path, notPath) && has(form.path, "\\.nif$")) {
            return form.path;
        }
    }
    return {};
}

std::vector<std::string> unusedModels()
{
    const auto loaded = lower(probe("loaded"));
    std::vector<std::string> found;
    for (const auto& form : forms("MISC")) {
        if (has(form.path, "\\.nif$") && !has(form.path, "icemesh") && loaded.find(form.path.substr(7)) == std::string::npos
            && has(probe("held " + form.path), "not loaded$")) {
            found.push_back(form.path);
            if (found.size() == 2) {
                break;
            }
        }
    }
    return found;
}

std::vector<std::string> partPaths(const std::string& what)
{
    std::vector<std::string> found;
    for (const auto& line : probeLines(what)) {
        const auto match = groups(line, R"(^\s+part (.+?) -> )");
        if (!match.empty()) {
            const auto path = meshPath(match[1]);
            if (std::ranges::find(found, path) == found.end()) {
                found.push_back(path);
            }
        }
    }
    return found;
}

std::vector<ActorInfo> actors(int radius)
{
    std::vector<ActorInfo> found;
    for (const auto& row : probeLines(std::format("actors {}", radius))) {
        const auto match = groups(row, R"(^\s+([0-9A-F]{8}) npc ([0-9A-F]{8}) (\S*) (.*?) d=(\d+) level (-?\d+) high (\w+) 3D (\w+) child (\w+) face (\S+))");
        if (match.empty()) {
            continue;
        }
        found.push_back({.id = match[1], .npc = match[2], .file = match[3], .name = match[4], .distance = std::stoi(match[5]),
                         .isHigh = equalsIgnoreCase(match[7], "true"), .has3D = equalsIgnoreCase(match[8], "true"),
                         .isChild = equalsIgnoreCase(match[9], "true"), .hasFace = !equalsIgnoreCase(match[10], "null")});
    }
    std::ranges::stable_sort(found, {}, &ActorInfo::distance);
    return found;
}

bool isUsed(const Run& run, const std::string& id)
{
    return std::ranges::any_of(run.usedActors, [&](const std::string& used) { return equalsIgnoreCase(used, id); });
}

std::optional<ActorInfo> selectActor(Run& run, const std::string& purpose, bool needsFacegen)
{
    const auto pick = [&]() -> std::optional<ActorInfo> {
        for (auto& actor : actors()) {
            if (actor.isHigh && actor.has3D && actor.hasFace && !actor.isChild && !isUsed(run, actor.id) && !actor.name.empty()
                && (!needsFacegen || has(probe("headparts " + actor.id), "facegen meshes"))) {
                return actor;
            }
        }
        return std::nullopt;
    };
    auto actor = pick();
    // The run used up the actors nearby: a copy of one placed at the player (facegen cases need a record's own face,
    // which a copy of a unique actor has).
    if (!actor && !purpose.empty()) {
        for (const auto& model : actors()) {
            if (model.isHigh && model.has3D && model.hasFace && !model.isChild && !model.name.empty() && !model.id.starts_with("FF")) {
                invoke("console player.placeatme " + model.npc);
                sleep(3);
                actor = pick();
                break;
            }
        }
    }
    if (actor && !purpose.empty()) {
        run.usedActors.push_back(actor->id);
    }
    return actor;
}

std::optional<ActorInfo> selectFighter(Run& run, const std::string& purpose)
{
    for (auto& actor : actors()) {
        if (actor.isHigh && actor.has3D && !isUsed(run, actor.id) && has(actor.name, "Guard|Soldier|Warrior|Legionnaire")) {
            if (!purpose.empty()) {
                run.usedActors.push_back(actor.id);
            }
            return actor;
        }
    }
    return std::nullopt;
}

std::optional<ActorInfo> placeActor(const std::string& form, double settleSeconds)
{
    std::set<std::string> before;
    for (const auto& actor : actors(3000)) {
        before.insert(actor.id);
    }
    invoke("console player.placeatme " + form);
    sleep(settleSeconds);
    for (auto& actor : actors(3000)) {
        if (!before.contains(actor.id) && actor.has3D) {
            return actor;
        }
    }
    return std::nullopt;
}

std::optional<Reference> subject(const std::string& filter, const std::string& exclude, bool place, const std::string& placeType,
                                 const std::string& placeFilter)
{
    auto found = findReference(filter, 4096, exclude);
    if (found || !place) {
        return found;
    }
    const auto form = modelForm(placeType.empty() ? filter : placeType, placeFilter, exclude);
    if (!form) {
        return std::nullopt;
    }
    invoke("console player.placeatme " + form->id);
    sleep(2);
    for (auto& reference : findReferences(form->path.substr(7), 1500, "", 20)) {
        if (equalsIgnoreCase(reference.base, form->id)) {
            return reference;
        }
    }
    return std::nullopt;
}

Result testReference(const std::string& filter, const std::string& exclude, const std::vector<std::string>& reload, double timeoutSeconds,
                     bool place)
{
    const auto found = subject(filter, exclude, place);
    if (!found) {
        return skip("no " + filter + " with a model nearby");
    }
    std::vector<std::string> commands;
    for (const auto& line : reload) {
        commands.push_back(withIds(line, found->path, *found));
    }
    auto result = swap({found->path}, "find " + found->id + "|icemesh", {.reload = commands, .timeoutSeconds = timeoutSeconds});
    result.detail = found->id + " " + found->path + ": " + result.detail;
    return result;
}

std::vector<Destructible> destructibles(int radius)
{
    std::vector<Destructible> found;
    for (const auto& line : probeLines(std::format("destructibles {}", radius))) {
        if (const auto match = groups(line, R"(^\s+([0-9A-F]{8}) base ([0-9A-F]{8}) \S+ d=(\d+) )"); !match.empty()) {
            found.push_back({.id = match[1], .base = match[2], .distance = std::stoi(match[3])});
        } else if (const auto stage = groups(line, R"(^\s+stage \d+ (.+)$)"); !stage.empty() && !found.empty()) {
            found.back().stages.push_back(meshPath(stage[1]));
        }
    }
    std::ranges::stable_sort(found, {}, &Destructible::distance);
    return found;
}

std::optional<Destructible> placeWeb()
{
    invoke(std::string("console player.placeatme ") + Forms::SPIDER_WEB);
    sleep(2);
    for (auto& web : destructibles()) {
        if (equalsIgnoreCase(web.base, Forms::SPIDER_WEB) && !web.stages.empty()) {
            return web;
        }
    }
    return std::nullopt;
}

std::optional<std::pair<int, int>> playerCell()
{
    const auto match = groups(probe("state"), R"(pos (-?\d+) (-?\d+) (-?\d+))");
    if (match.empty()) {
        return std::nullopt;
    }
    return std::pair {static_cast<int>(std::floor(std::stod(match[1]) / 4096)), static_cast<int>(std::floor(std::stod(match[2]) / 4096))};
}

std::vector<LodBlock> lodBlocks()
{
    std::vector<LodBlock> found;
    const auto cell = playerCell();
    if (!cell) {
        return found;
    }
    const int baseX = static_cast<int>(std::floor(cell->first / 4.0)) * 4;
    const int baseY = static_cast<int>(std::floor(cell->second / 4.0)) * 4;
    // Nearest first: farther blocks stream in and out while the player moves.
    for (const int dx : {8, -8, 0, 12, -12}) {
        for (const int dy : {0, 8, -8, 12, -12}) {
            if (dx == 0 && dy == 0) {
                continue;
            }
            const int x = baseX + dx;
            const int y = baseY + dy;
            const auto what = std::format("lod 4|{}|{}", x, y);
            const auto text = probe(what);
            if (!has(text, "node ")) {
                continue;
            }
            found.push_back({.probe = what,
                             .hasObjects = has(text, "objects 0x[0-9a-f]{4,} block 0x[0-9a-f]{4,}"),
                             .hasTerrain = has(text, "terrain 0x[0-9a-f]{4,}"),
                             .hasTrees = has(text, "trees 0x[0-9a-f]{4,} block 0x[0-9a-f]{4,}"),
                             .objects = std::format("meshes\\terrain\\tamriel\\objects\\tamriel.4.{}.{}.bto", x, y),
                             .terrain = std::format("meshes\\terrain\\tamriel\\tamriel.4.{}.{}.btr", x, y),
                             .trees = std::format("meshes\\terrain\\tamriel\\trees\\tamriel.4.{}.{}.btt", x, y)});
        }
    }
    return found;
}

SourceMap armorSource(const std::string& part)
{
    static const std::vector<std::string> kinds {"cuirass", "torso", "body", "boots", "feet", "gauntlets", "gloves",
                                                 "hands", "helmet", "hood", "hat", "head", "shield"};
    const auto file = leafOf(part);
    const auto kind = std::ranges::find_if(kinds, [&](const std::string& each) { return has(file, each); });
    if (kind == kinds.end()) {
        return {};
    }
    const auto folder = parentOf(part);
    const bool isWeighted = has(part, R"(_[01]\.nif$)");
    std::optional<Form> other;
    for (auto& form : forms("ARMA", *kind)) {
        if (!form.path.empty() && !equalsIgnoreCase(parentOf(form.path), folder) && has(form.path, R"(_[01]\.nif$)") == isWeighted
            && !has(form.path, "1stperson")) {
            other = form;
            break;
        }
    }
    if (!other) {
        return {};
    }
    SourceMap map;
    const auto sources = weightPaths(other->path);
    const auto paths = weightPaths(part);
    for (std::size_t i = 0; i < paths.size(); i++) {
        map[paths[i]] = sources[std::min(i, sources.size() - 1)];
    }
    return map;
}

Result checkWater(Result result)
{
    sleep(1);
    const auto updates = probe("waterupdates");
    if (has(updates, "stale [1-9]")) {
        return fail(result.detail + "; the water collision manager kept stale updates: " + firstLine(updates));
    }
    if (has(updates, "water updates 0 ") && has(probe("water"), "water ref")) {
        return fail(result.detail + "; no water reference has collision after the reload");
    }
    result.detail += "; " + firstLine(updates);
    return result;
}

std::optional<EditedMesh> editTexturePath(const std::string& path)
{
    const auto dump = commandFolder() / "edit-source.nif";
    invoke(std::format("dump {}|{}", path, dump.string()));
    std::ifstream input(dump, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    const auto text = lower(bytes);
    const auto at = text.find("textures\\");
    if (at == std::string::npos) {
        return std::nullopt;
    }
    const auto letter = at + 9;
    bytes[letter] = bytes[letter] == 'Q' ? 'Z' : 'Q';
    const auto edited = commandFolder() / "edit-result.nif";
    std::ofstream output(edited, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    const auto end = text.find(".dds", at);
    const auto length = end == std::string::npos ? std::size_t {12} : std::max<std::size_t>(end - at, 12);
    return EditedMesh {.file = edited.string(), .marker = bytes.substr(at, length)};
}

// ------------------------------------------------------------------------------------------------------------ acting

bool draw(const std::string& id, bool isDrawn)
{
    const std::string wanted = isDrawn ? "drawn true" : "weapon 0\\b";
    // A call while the weapon is still being drawn or sheathed changes nothing, so it is made again until it took; the
    // action the call performs is tried too, on its own.
    const auto start = std::chrono::steady_clock::now();
    const auto deadline = start + std::chrono::seconds(10);
    int attempt = 0;
    bool isMoved = false;
    do {
        if (has(probe("casting " + id), wanted)) {
            return true;
        }
        // A player an earlier case left in a state that refuses drawing (a cast, a furniture exit) is moved to where it
        // stands once, which ends that state.
        if (id == PLAYER && !isMoved && std::chrono::steady_clock::now() - start > std::chrono::seconds(5)) {
            invoke("console player.moveto player");
            sleep(1);
            isMoved = true;
        }
        const auto command = attempt % 2 == 1 ? std::format("action {}|{}", id, isDrawn ? "ActionDraw" : "ActionSheath")
                                              : std::format("draw {}|{}", id, isDrawn ? 1 : 0);
        invoke(command);
        attempt++;
        if (waitProbe("casting " + id, [&](const std::string& text) { return has(text, wanted); }, 2)) {
            return true;
        }
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

bool hands(bool isDrawn) { return draw(PLAYER, isDrawn); }

bool enterCombat(const std::string& id)
{
    invoke("combat " + id);
    return waitProbe("casting " + id, [](const std::string& text) { return has(text, "drawn true"); }, 10).has_value();
}

void exitCombat(const std::string& id)
{
    std::vector<std::string> fighting {id};
    for (int attempt = 0; attempt < 5; attempt++) {
        std::vector<std::string> commands;
        for (const auto& each : fighting) {
            commands.push_back("combat " + each + "|stop");
        }
        commands.push_back("console player.stopcombat");
        commands.push_back("console player.stopcombatalarm");
        invoke(commands);
        sleep(1);
        fighting.clear();
        for (const auto& actor : actors()) {
            if (has(probe("casting " + actor.id), "combat true")) {
                fighting.push_back(actor.id);
            }
        }
        if (fighting.empty()) {
            return;
        }
    }
    logRun("still in combat after the case: " + join(fighting, ", "));
}

std::string castingArt(const std::string& spell)
{
    for (const auto& line : probeLines("form " + spell)) {
        if (const auto match = groups(line, R"(casting art [0-9A-F]{8} (\S.*?\.nif) projectile)"); !match.empty()) {
            return meshPath(match[1]);
        }
    }
    return {};
}

std::string equippedPart(const std::string& item, const std::string& pattern)
{
    invoke({"console player.additem " + item + " 1", "console player.equipitem " + item});
    sleep(2);
    for (const auto& path : partPaths("ref " + PLAYER)) {
        if (has(path, pattern)) {
            return path;
        }
    }
    return {};
}

// ------------------------------------------------------------------------------------------------------------ api

std::optional<std::string> papyrusResult(const std::string& function, const std::string& argument)
{
    invoke("papyrus " + function + "|" + argument);
    return waitProbe("papyrus " + function, [](const std::string& text) { return !has(text, "pending"); });
}

Result testPapyrus(const std::string& function, const std::string& argument, const std::string& filter, bool place)
{
    if (has(probe("papyrus"), "no script")) {
        return fail("MeshReloadFramework.pex did not load");
    }
    auto result = testReference(filter, SUBJECT_EXCLUDE, {"papyrus " + function + "|" + argument}, 6, place);
    if (result.status != "pass") {
        return result;
    }
    const auto returned = waitProbe("papyrus " + function, [](const std::string& text) { return !has(text, "pending"); });
    if (!returned || !has(*returned, "^" + function + " true$")) {
        return fail("MeshReloadFramework." + function + " returned: " + returned.value_or(""));
    }
    result.detail += ", returned true";
    return result;
}

Result testDone(const std::string& path, const std::string& what, const std::vector<std::string>& reload, const std::string& expect,
                const DoneOptions& options)
{
    const auto shows = options.shows ? options.shows : [](const std::string& text, const std::string&) { return showsReplacement(text); };
    const auto before = probe(what);
    if (shows(before, before)) {
        return fail("the probe shows the replacement before the swap: " + before);
    }
    struct Step {
        std::string step;
        bool isDone;
        bool isShown;
        std::string events;
    };
    std::vector<Step> steps;
    for (const std::string step : {"swap", "restore"}) {
        invoke("donereset");
        if (step == "swap") {
            serve({path}, options.source, reload);
        } else {
            restore({path}, reload);
        }
        const auto done = waitProbe("done", [&](const std::string& text) { return hasLine(text, expect); }, options.timeoutSeconds);
        steps.push_back({step, done.has_value(), shows(probe(what), before), probe("modevents")});
    }
    for (const auto& step : steps) {
        if (!step.isDone) {
            return fail("the " + step.step + " was not reported done: " + probe("done"));
        }
        if (step.isShown != (step.step == "swap")) {
            return fail("the " + step.step + " was reported done before it showed");
        }
        if (!options.event.empty() && !hasLine(step.events, options.event)) {
            return fail("no mod event " + options.event + " for the " + step.step + ": " + step.events);
        }
    }
    return pass(expect + " reported done with the swap and the restore shown" + (options.event.empty() ? "" : ", " + options.event + " sent"));
}

Result testWatch(const std::vector<std::string>& watch, const std::vector<std::string>& unwatch, const std::string& scope,
                 const WatchCheck& check)
{
    // A path an earlier case served stays in the resource registry, which outranks the file the base loads. A base with
    // a second reference near shows what else a change reloads.
    std::vector<Reference> candidates;
    for (auto& reference : findReferences("STAT", 4096, SUBJECT_EXCLUDE, 40)) {
        if (has(probe("served " + reference.path), " no$")) {
            candidates.push_back(reference);
        }
    }
    std::optional<Reference> chosen;
    for (const auto& candidate : candidates) {
        const auto count = std::ranges::count_if(candidates, [&](const Reference& each) { return equalsIgnoreCase(each.base, candidate.base); });
        if (count >= 2) {
            chosen = candidate;
            break;
        }
    }
    if (!chosen && !candidates.empty()) {
        chosen = candidates.front();
    }
    if (!chosen) {
        return skip("no static nearby whose mesh was not served");
    }
    const auto& found = *chosen;
    std::optional<Reference> other;
    for (const auto& candidate : candidates) {
        if (equalsIgnoreCase(candidate.base, found.base) && !equalsIgnoreCase(candidate.id, found.id)) {
            other = candidate;
            break;
        }
    }
    const auto folder = commandFolder();
    const std::string path = "meshes\\mrftest\\watch.nif";
    if (!has(probe("loose " + path), "exists$")) {
        invoke(std::format("dump {}|{}", found.path, (folder / "watch-startup.nif").string()));
        return skip("the loose file it watches goes in the test mod before the game starts: run again");
    }
    const auto oldModel = found.path.substr(7);
    const auto what = "find " + found.id + "|icemesh";
    const auto shows = [](const std::string& text) { return has(text, "(3rd|1st) [1-9]"); };
    const auto runLines = [&](const std::vector<std::string>& commands) {
        std::vector<std::string> outputs;
        for (const auto& line : commands) {
            outputs.push_back(invoke(withIds(line, path, found)));
            sleep(0.3);
        }
        return join(outputs, "\n");
    };
    const auto original = (folder / "watch-original.nif").string();
    const auto replacement = (folder / "watch-replacement.nif").string();
    invoke({"dump " + path + "|" + original, "dump " + REPLACEMENT + "|" + replacement});
    const auto finish = [&] {
        invoke({"unwatch " + path, "unwatchref " + found.id, "unwatchbase " + found.base, "writeloose " + path + "|" + original,
                "setmodel " + found.base + "|" + oldModel, "base " + found.base});
        waitProbe(what, [&](const std::string& text) { return !shows(text); });
    };
    const auto body = [&]() -> Result {
        invoke({"setmodel " + found.base + "|mrftest\\watch.nif", "base " + found.base});
        sleep(1);
        const auto loaded = probe("ref " + found.id);
        if (has(loaded, " 3D null")) {
            return fail(found.id + " did not load " + path + ": " + loaded);
        }
        if (shows(probe(what))) {
            return fail(path + " shows the replacement before the change");
        }
        auto logStart = logCount();
        if (check) {
            if (const auto failure = check("watch", runLines(watch), logStart); !failure.empty()) {
                return fail(failure);
            }
        } else {
            runLines(watch);
        }

        invoke({"donereset", "writeloose " + path + "|" + replacement});
        if (!waitProbe(what, shows, 8)) {
            return fail("the watched file changed, but " + found.id + " did not reload");
        }
        const auto reported = scope == "mesh" ? "path " + path : scope == "reference" ? "reference " + found.id : "base " + found.base;
        if (!waitProbe("done", [&](const std::string& text) { return hasLine(text, reported); }, 4)) {
            return fail("the watcher's reload was not reported done as " + reported);
        }
        std::string scopeDetail = "no other reference of the base near";
        if (other) {
            const bool otherShows = shows(probe("find " + other->id + "|icemesh"));
            if (scope == "reference" && otherShows) {
                return fail(other->id + ", another reference of the base, reloaded too");
            }
            if (scope != "reference" && !otherShows) {
                return fail(other->id + ", another reference of the base, did not reload");
            }
            scopeDetail = scope == "reference" ? other->id + " of the same base kept its model" : other->id + " of the same base reloaded too";
        }
        invoke("writeloose " + path + "|" + original);
        if (!waitProbe(what, [&](const std::string& text) { return !shows(text); }, 8)) {
            return fail("the file changed back, but " + found.id + " did not reload");
        }

        logStart = logCount();
        if (check) {
            if (const auto failure = check("unwatch", runLines(unwatch), logStart); !failure.empty()) {
                return fail(failure);
            }
        } else {
            runLines(unwatch);
        }
        invoke("writeloose " + path + "|" + replacement);
        sleep(3);
        if (shows(probe(what))) {
            return fail(found.id + " reloaded after the watch ended");
        }
        return pass(found.id + " showing " + path + " reloaded on each change while watched, not after; " + scopeDetail);
    };
    try {
        auto result = body();
        finish();
        return result;
    } catch (...) {
        finish();
        throw;
    }
}

Result inConsole(const std::function<Result()>& body)
{
    invoke("menu open|Console");
    sleep(0.8);
    try {
        auto result = body();
        invoke("menu close|Console");
        return result;
    } catch (...) {
        invoke("menu close|Console");
        throw;
    }
}

Result testConsoleWatch(const std::vector<std::string>& watch, const std::vector<std::string>& unwatch, const std::string& scope,
                        const std::string& stopped)
{
    return inConsole([&] {
        return testWatch(watch, unwatch, scope, [&](const std::string& step, const std::string&, std::size_t logStart) -> std::string {
            sleep(0.3);
            const auto printed = consoleLines(logStart);
            const auto expected = step == "watch" ? std::string("^mrf: watching ") : stopped;
            if (std::ranges::none_of(printed, [&](const std::string& line) { return has(line, expected); })) {
                return "the console did not print '" + expected + "': " + join(printed, "; ");
            }
            return {};
        });
    });
}

Result testPapyrusWatch(const std::string& watch, const std::string& unwatch, const std::string& scope)
{
    return testWatch({"papyrus " + watch}, {"papyrus " + unwatch}, scope, [](const std::string&, const std::string& text, std::size_t) -> std::string {
        std::vector<std::string> functions;
        for (const auto& function : allGroups(text, R"(MeshReloadFramework\.(MRF_\w+)\()")) {
            if (std::ranges::find(functions, function) == functions.end()) {
                functions.push_back(function);
            }
        }
        for (const auto& function : functions) {
            const auto returned = waitProbe("papyrus " + function, [](const std::string& t) { return !has(t, "pending"); });
            if (!returned || !has(*returned, "^" + function + " true$")) {
                return function + " returned: " + returned.value_or("");
            }
        }
        return {};
    });
}

// ------------------------------------------------------------------------------------------------------------ scenes

std::string enterScene(const std::vector<std::string>& commands, double settleSeconds)
{
    const auto before = probe("state");
    invoke(commands);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    std::string state;
    do {
        sleep(2);
        state = probe("state");
    } while (std::chrono::steady_clock::now() < deadline && (equalsIgnoreCase(state, before) || !has(state, "3D True")));
    sleep(settleSeconds);
    return state;
}

}
// NOLINTEND
