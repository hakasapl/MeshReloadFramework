#pragma once

// What the in-game cases share: the test plugin's commands and probes run on the main thread, waits, mesh swaps and
// the subjects the cases pick. A case runs on the runner's thread (Runner.h) and returns a Result; each step that
// touches the game posts to the main thread and waits for it there, as a command line the plugin understands (the
// commands and probes test/README.md lists), so a case reads as the steps a person would type.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace MRFTest {

/// @brief Runs one command line of the test plugin (a command, or "probe <kind> ..."); main thread only (MRFTest.cpp).
std::string runLine(const std::string& line);

/// @brief The folder next to SKSE's logs the plugin writes to (MRFTest\).
const std::filesystem::path& commandFolder();

namespace Harness {

/// @brief A case's outcome: pass, fail, skip (nothing to test here; the detail says why) or info (a report, no verdict).
struct Result {
    std::string status;
    std::string detail;
};

inline Result pass(std::string detail = {}) { return {"pass", std::move(detail)}; }
inline Result fail(std::string detail) { return {"fail", std::move(detail)}; }
inline Result skip(std::string detail) { return {"skip", std::move(detail)}; }
inline Result info(std::string detail) { return {"info", std::move(detail)}; }

/// @brief What a run shares between its cases.
struct Run {
    std::vector<std::string> usedActors; // Actors a case has used up (killed, decapitated, changed).
};

/// @brief Vanilla Skyrim.esm forms the cases use.
namespace Forms {
    inline constexpr const char* CANDLELIGHT = "00043324";
    inline constexpr const char* FLAMES = "00012FCD";
    inline constexpr const char* FIREBOLT = "0001C789";
    inline constexpr const char* HEALING = "00012FCC";
    inline constexpr const char* CONJURE_FAMILIAR = "000640B6";
    inline constexpr const char* BOUND_SWORD = "000211EB";
    inline constexpr const char* IRON_SWORD = "00012EB7";
    inline constexpr const char* IRON_SHIELD = "00012EB6";
    inline constexpr const char* IRON_HELMET = "00012E4D";
    inline constexpr const char* HUNTING_BOW = "00013985";
    inline constexpr const char* IRON_ARROW = "0001397D";
    inline constexpr const char* HAZARD = "00057A8C";     // A lasting fire hazard.
    inline constexpr const char* EXPLOSION = "000439C0";
    inline constexpr const char* SPIDER_WEB = "000999E6"; // A destructible web whose stage model is preloaded.
    inline constexpr const char* AURORA_WEATHER = "0010D9EC";
}

/// @brief The default replacement: a vanilla mesh whose tree is easy to recognize (IceMesh shapes under FrostBarrier01).
inline const std::string REPLACEMENT = "meshes\\magic\\frostbarrier01.nif";

/// @brief The player's form ID as the commands take it.
inline const std::string PLAYER = "00000014";

/// @brief The usual exclusion for a subject's model: markers, effects, water and LOD blocks.
inline const std::string SUBJECT_EXCLUDE = "marker|fx|water|\\.bto$";

// ------------------------------------------------------------------------------------------------------------ channel

/// @brief Runs command lines in one main-thread task, as the command file does, and returns what they printed: each
/// line echoed as "> line", then its result. Throws when the game does not answer in time.
std::string invoke(const std::vector<std::string>& lines, double timeoutSeconds = 60);
std::string invoke(std::initializer_list<std::string> lines, double timeoutSeconds = 60);
std::string invoke(const std::string& line, double timeoutSeconds = 60);

/// @brief What one probe printed, without the echoed command line.
std::string probe(const std::string& what);

/// @brief The probe's non-empty lines.
std::vector<std::string> probeLines(const std::string& what);

using TextTest = std::function<bool(const std::string&)>;

/// @brief Repeats a probe until the test passes on its output, and returns that output (nothing on a timeout).
std::optional<std::string> waitProbe(const std::string& what, const TextTest& until, double timeoutSeconds = 6);

void sleep(double seconds);

// ------------------------------------------------------------------------------------------------------------ text

/// @brief Whether the text has a match of the pattern, ignoring case, as PowerShell's -match.
bool has(const std::string& text, const std::string& pattern);

/// @brief The same, minding case, as -cmatch.
bool hasCase(const std::string& text, const std::string& pattern);

/// @brief The first match's groups ([0] is the whole match), ignoring case; empty when there is none.
std::vector<std::string> groups(const std::string& text, const std::string& pattern);

/// @brief Every match's first group, ignoring case.
std::vector<std::string> allGroups(const std::string& text, const std::string& pattern);

/// @brief The text's lines, trimmed of '\r', the empty ones left out.
std::vector<std::string> lines(const std::string& text);

/// @brief Whether a probe's output has the line, trimmed, ignoring case.
bool hasLine(const std::string& text, const std::string& line);

std::string join(const std::vector<std::string>& parts, const std::string& separator);
std::string lower(std::string text);
std::string trim(const std::string& text);
std::string firstLine(const std::string& text);

/// @brief Whether the text holds the part, ignoring case.
bool contains(const std::string& text, const std::string& part);

bool equalsIgnoreCase(const std::string& left, const std::string& right);

/// @brief Escapes a literal for a pattern.
std::string escape(const std::string& literal);

std::string upper(std::string text);

/// @brief A number rounded to the digits, written as PowerShell writes [math]::Round's result (5.4, 0, 106.1).
std::string number(double value, int digits = 1);

/// @brief Whether a line of the list matches the pattern, ignoring case.
bool anyMatch(const std::vector<std::string>& list, const std::string& pattern);

/// @brief Whether the list has the line, ignoring case, as PowerShell's -contains.
bool containsLine(const std::vector<std::string>& list, const std::string& line);

/// @brief Runs a step when the scope ends however it ends, as a finally block; its own failure is dropped.
struct Finally {
    std::function<void()> step;
    explicit Finally(std::function<void()> scopeEnd) : step(std::move(scopeEnd)) {}
    Finally(const Finally&) = delete;
    Finally& operator=(const Finally&) = delete;
    ~Finally()
    {
        try {
            step();
        } catch (...) {
        }
    }
};

/// @brief Probe text without object addresses and in no particular order, to compare what two loads show.
std::string content(const std::string& text);

/// @brief A model as records spell it ("Clutter/x.nif", "Data\Meshes\x.nif") as a lowercase meshes\ path.
std::string meshPath(const std::string& model);

/// @brief A meshes\ path as records spell it, relative to meshes\.
std::string recordPath(const std::string& path);

/// @brief A weighted model's two files (_0 and _1), or just the path.
std::vector<std::string> weightPaths(const std::string& path);

// ------------------------------------------------------------------------------------------------------------ log

/// @brief The framework log's line count, to read what a step logged after it.
std::size_t logCount();

std::vector<std::string> logLines(std::size_t after);

/// @brief What the mrf console command printed since the log line count, from the framework's log.
std::vector<std::string> consoleLines(std::size_t after);

/// @brief Whether a log line since the count says a path was retired: "what the reload does not reach keeps the old".
std::optional<std::string> retiredLine(std::size_t after, const std::vector<std::string>& paths);

// ------------------------------------------------------------------------------------------------------------ swaps

using SourceMap = std::map<std::string, std::string>;

/// @brief Serves each path with the source's bytes (a path or "file:" + a local file), or with its own source from the
/// map, then runs the reload commands (default: "mesh <path>" for each).
std::string serve(const std::vector<std::string>& paths, const std::string& source = REPLACEMENT,
                  const std::vector<std::string>& reload = {}, const SourceMap& sources = {});

std::string restore(const std::vector<std::string>& paths, const std::vector<std::string>& reload = {});

/// @brief True while a probe shows the replacement: its shapes, or for "find" probes a count above zero.
bool showsReplacement(const std::string& text);

/// @brief True while the probe shows the replacement's shape names, minding case (effect and casting probes).
bool showsIceMesh(const std::string& text);

struct SwapOptions {
    TextTest shows = showsReplacement;
    std::string source = REPLACEMENT;
    std::vector<std::string> reload;
    double timeoutSeconds = 6;
};

/// @brief The common case: serves the paths with the replacement and reloads them; passes when the probe then shows the
/// replacement and, once the original is served and reloaded again, no longer does.
Result swap(const std::vector<std::string>& paths, const std::string& probe, const SwapOptions& options = {});

struct ChangeOptions {
    std::string source;
    std::vector<std::string> reload;
    bool comparePointers = false;
    double timeoutSeconds = 6;
    SourceMap sources;
};

/// @brief For probes that show content rather than the replacement's names: passes when the probe's content changes
/// after the swap and comes back after the restore. comparePointers compares the addresses instead (LOD blocks).
Result change(const std::vector<std::string>& paths, const std::string& probe, const ChangeOptions& options);

// ------------------------------------------------------------------------------------------------------------ world

struct Reference {
    std::string id;
    std::string type;
    std::string base;
    double distance = 0;
    double scale = 1;
    std::string path; // A meshes\ path.
};

/// @brief The nearest references with 3D whose base has the form type (four capitals: STAT, MISC...) or whose model
/// path holds the filter, nearest first.
std::vector<Reference> findReferences(const std::string& filter, int radius = 4096, const std::string& exclude = "", int first = 1);

std::optional<Reference> findReference(const std::string& filter, int radius = 4096, const std::string& exclude = "");

struct Form {
    std::string id;
    std::string name;
    std::string path; // A meshes\ path, or empty.
};

/// @brief A static nearby whose mesh the test plugin does not serve and no loose file is at: one the game reads from an
/// archive in a vanilla game.
std::optional<Reference> unservedStatic();

/// @brief The statics nearby with a directional material (snow, moss), which Clone3D builds from a processed copy.
std::vector<std::string> directionalMaterialStatics();

struct MaterialStatic {
    std::string id;
    std::string path;
    bool isPlaced = false; // Placed by materialStatic(): the case disables it after.
};

/// @brief A static nearby with a directional material, scaled or at scale 1; when there is none (the vanilla coast has
/// none), one placed at the player from a record that has one, and scaled for a scaled one.
std::optional<MaterialStatic> materialStatic(bool isScaled);

/// @brief Forms of a type whose model path or name holds the filter.
std::vector<Form> forms(const std::string& type, const std::string& filter = "");

/// @brief The first form of a type with a .nif model whose model or name holds the filter and whose model does not
/// match the exclusion.
std::optional<Form> modelForm(const std::string& type, const std::string& filter = "", const std::string& exclude = "");

/// @brief Another model of a form type than the given one, by a filter on its path or name.
std::string spareFormPath(const std::string& type, const std::string& filter, const std::string& notPath);

/// @brief MISC models that nothing loaded shows and the model database does not hold, to give a form a model of its own.
std::vector<std::string> unusedModels();

/// @brief The biped part models a reference's "ref" (or "firstperson") probe lists.
std::vector<std::string> partPaths(const std::string& probe);

struct ActorInfo {
    std::string id;
    std::string npc;
    std::string file;
    std::string name;
    int distance = 0;
    bool isHigh = false;
    bool has3D = false;
    bool isChild = false;
    bool hasFace = false;
};

/// @brief Loaded actors besides the player, nearest first.
std::vector<ActorInfo> actors(int radius = 4096);

/// @brief Whether a run used the actor up.
bool isUsed(const Run& run, const std::string& id);

/// @brief A nearby high-process adult with 3D and a face, other than the ones the run used up; with a purpose, one the
/// run uses up, and a copy of one placed at the player when there is none left. needsFacegen skips actors whose base is
/// made at runtime (leveled ones), which have no facegen file.
std::optional<ActorInfo> selectActor(Run& run, const std::string& purpose = "", bool needsFacegen = false);

/// @brief A nearby actor that fights rather than flees (a guard or soldier), other than the used ones.
std::optional<ActorInfo> selectFighter(Run& run, const std::string& purpose = "");

/// @brief An actor placed at the player from a form, the one that appeared (nothing when none did).
std::optional<ActorInfo> placeActor(const std::string& form, double settleSeconds = 3);

/// @brief The nearest reference of a form type (or with a model path holding the filter); with place, when there is
/// none, one placed at the player from the first form of placeType whose model holds placeFilter.
std::optional<Reference> subject(const std::string& filter, const std::string& exclude = SUBJECT_EXCLUDE, bool place = false,
                                 const std::string& placeType = "", const std::string& placeFilter = "");

/// @brief Swaps the model of the nearest reference of a type (or model filter) and checks the reference shows it. The
/// reload commands may hold {id}, {base} and {path}.
Result testReference(const std::string& filter, const std::string& exclude = SUBJECT_EXCLUDE,
                     const std::vector<std::string>& reload = {}, double timeoutSeconds = 6, bool place = false);

struct Destructible {
    std::string id;
    std::string base;
    int distance = 0;
    std::vector<std::string> stages; // meshes\ paths.
};

/// @brief Destructible references with 3D near the player, nearest first.
std::vector<Destructible> destructibles(int radius = 600);

/// @brief The spider web placed in front of the player, with its stage model.
std::optional<Destructible> placeWeb();

struct LodBlock {
    std::string probe;
    bool hasObjects = false;
    bool hasTerrain = false;
    bool hasTrees = false;
    std::string objects;
    std::string terrain;
    std::string trees;
};

/// @brief Level 4 LOD blocks of Tamriel loaded around the player, nearest first.
std::vector<LodBlock> lodBlocks();

/// @brief The player's exterior cell grid coordinates, from its position.
std::optional<std::pair<int, int>> playerCell();

/// @brief For a skinned armor part, another armor addon's model of the same kind from another folder, as a map from
/// each file of the part (both of a weighted pair) to the matching file of the other model.
SourceMap armorSource(const std::string& part);

/// @brief After a water reload: the water collision manager must not update a placeable water whose phantom went with
/// the old 3D, and every water reference must have one again.
Result checkWater(Result result);

/// @brief A copy of a mesh with the first texture path changed by one letter (same length), and the changed text.
struct EditedMesh {
    std::string file;
    std::string marker;
};

std::optional<EditedMesh> editTexturePath(const std::string& path);

// ------------------------------------------------------------------------------------------------------------ acting

/// @brief Draws or sheathes an actor's weapon, or readies or lowers its hands, as the ready-weapon control does for the
/// player (no input, no window focus); returns whether it got there. Another actor sheathes again at once outside
/// combat (enterCombat draws one).
bool draw(const std::string& id, bool isDrawn = true);

/// @brief The player's hands, through draw().
bool hands(bool isDrawn);

/// @brief Puts an actor in combat with the player (god mode is on) through Actor::StartCombat, so it draws as its AI
/// does; returns whether it drew.
bool enterCombat(const std::string& id);

/// @brief Ends the combat: the actor's, the player's and that of everyone nearby who joined it, again until no one
/// nearby fights. An actor left in combat when the player travels crashed the game in its combat AI.
void exitCombat(const std::string& id);

/// @brief The casting art model of a spell's first effect that has one (a meshes\ path), from its record.
std::string castingArt(const std::string& spell);

/// @brief Equips an item on the player and returns the part path its biped shows (matched by a pattern).
std::string equippedPart(const std::string& item, const std::string& pattern);

// ------------------------------------------------------------------------------------------------------------ api

/// @brief Calls a function of the framework's script through the VM and waits for what it returned.
std::optional<std::string> papyrusResult(const std::string& function, const std::string& argument = "");

/// @brief testReference through the framework's script: the reload is "papyrus <function>|<argument>", and the case
/// passes when the reference shows the swap and the function returned true.
Result testPapyrus(const std::string& function, const std::string& argument, const std::string& filter, bool place = false);

struct DoneOptions {
    std::string event;
    std::string source = REPLACEMENT;
    std::function<bool(const std::string& text, const std::string& before)> shows;
    double timeoutSeconds = 10;
};

/// @brief Swaps a path and reloads it, and passes when the done callback reports the expected line with the probe
/// showing the swap at that moment (done is not reported early), the mod event was sent, and the same for the restore.
Result testDone(const std::string& path, const std::string& probe, const std::vector<std::string>& reload, const std::string& expect,
                const DoneOptions& options = {});

/// @brief How a watch case checks a step: takes "watch" or "unwatch", the commands' output and the framework log's line
/// count before them, and says what failed (empty when nothing did).
using WatchCheck = std::function<std::string(const std::string& step, const std::string& text, std::size_t logStart)>;

/// @brief Points a nearby static's base at the loose file the test mod had at startup (meshes\mrftest\watch.nif),
/// watches it with the watch lines, and passes when changing the file reloads the static, the done callback reports it,
/// and after the unwatch lines a change no longer reloads. The scope ("mesh", "reference", "base") says what else a change
/// reloads. The lines may hold {path}, {id} and {base}.
Result testWatch(const std::vector<std::string>& watch, const std::vector<std::string>& unwatch, const std::string& scope = "mesh",
                 const WatchCheck& check = {});

/// @brief testWatch through the console: the console printed that it watches, and that it no longer does.
Result testConsoleWatch(const std::vector<std::string>& watch, const std::vector<std::string>& unwatch, const std::string& scope = "mesh",
                        const std::string& stopped = "^mrf: no longer watching");

/// @brief testWatch through the framework's script: each MRF_ function called returned true.
Result testPapyrusWatch(const std::string& watch, const std::string& unwatch, const std::string& scope = "mesh");

/// @brief Opens the console, runs the body, and closes the console again.
Result inConsole(const std::function<Result()>& body);

// ------------------------------------------------------------------------------------------------------------ scenes

/// @brief Runs a scene's commands and waits until the player stands in a loaded cell with 3D, plus a few seconds;
/// returns the state it ends in.
std::string enterScene(const std::vector<std::string>& commands, double settleSeconds = 8);

/// @brief A step's failure that ends the case, with what to report.
struct CaseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

}
}
