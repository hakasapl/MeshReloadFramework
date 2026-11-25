// The bytes the game reads: paths served from memory through the resource registry (outranking loose
// files and archives), and loose files written to Data.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

namespace {

using RegisterPathFn = bool (*)(const char*, RE::BSTSmartPointer<RE::BSResource::Stream>&);

using ResolvePathFn
    = std::uint32_t (*)(const char*, RE::BSTSmartPointer<RE::BSResource::Stream>&, bool, RE::BSResource::Location*);

bool resolve(const std::string& path, RE::BSTSmartPointer<RE::BSResource::Stream>& stream)
{
    static const REL::Relocation<ResolvePathFn> fn {REL::RelocationID(68484, 69839)};
    return fn(path.c_str(), stream, false, nullptr) == 0 && stream;
}

bool readAll(const std::string& path, std::vector<std::byte>& bytes)
{
    RE::BSTSmartPointer<RE::BSResource::Stream> stream;
    if (!resolve(path, stream) || stream->DoOpen() != RE::BSResource::ErrorCode::kNone) {
        return false;
    }
    bytes.resize(stream->totalSize);
    std::uint64_t total = 0;
    while (total < bytes.size()) {
        std::uint64_t read = 0;
        if (stream->DoRead(bytes.data() + total, bytes.size() - total, read) != RE::BSResource::ErrorCode::kNone
            || read == 0) {
            break;
        }
        total += read;
    }
    stream->DoClose();
    return total == bytes.size();
}

class MemoryStream final : public RE::BSResource::Stream {
public:
    MemoryStream(std::string path, std::shared_ptr<const std::vector<std::byte>> bytes)
        : m_path(std::move(path))
        , m_bytes(std::move(bytes))
    {
        totalSize = static_cast<std::uint32_t>(m_bytes->size());
    }

    RE::BSResource::ErrorCode DoOpen() override
    {
        m_position = 0;
        totalSize = static_cast<std::uint32_t>(m_bytes->size());
        return RE::BSResource::ErrorCode::kNone;
    }
    void DoClose() override { m_position = 0; }
    RE::BSResource::ErrorCode DoGetInfo(RE::BSResource::Info& info) override
    {
        info.modifyTime = {};
        info.createTime = {};
        info.fileSize = m_bytes->size();
        return RE::BSResource::ErrorCode::kNone;
    }
    void DoClone(RE::BSTSmartPointer<RE::BSResource::Stream>& stream) const override
    {
        stream.reset(new MemoryStream(m_path, m_bytes));
    }
    RE::BSResource::ErrorCode DoRead(void* buffer, std::uint64_t toRead, std::uint64_t& read) const override
    {
        const auto remaining = m_bytes->size() - std::min<std::uint64_t>(m_position, m_bytes->size());
        read = std::min(toRead, remaining);
        if (read != 0) {
            std::memcpy(buffer, m_bytes->data() + m_position, read);
        }
        m_position += read;
        return RE::BSResource::ErrorCode::kNone;
    }
    RE::BSResource::ErrorCode DoWrite(const void*, std::uint64_t, std::uint64_t& written) const override
    {
        written = 0;
        return RE::BSResource::ErrorCode::kUnsupported;
    }
    RE::BSResource::ErrorCode DoSeek(std::uint64_t toSeek, RE::BSResource::SeekMode mode, std::uint64_t& sought) const override
    {
        const std::uint64_t size = m_bytes->size();
        std::uint64_t target = toSeek;
        if (mode == RE::BSResource::SeekMode::kCur) {
            target = m_position + toSeek;
        } else if (mode == RE::BSResource::SeekMode::kEnd) {
            target = size + toSeek;
        }
        m_position = std::min(target, size);
        sought = m_position;
        return RE::BSResource::ErrorCode::kNone;
    }
    bool DoGetName(RE::BSFixedString& name) const override
    {
        name = m_path.c_str();
        return true;
    }

private:
    std::string m_path;
    std::shared_ptr<const std::vector<std::byte>> m_bytes;
    mutable std::uint64_t m_position = 0;
};

}

std::map<std::string, std::shared_ptr<const std::vector<std::byte>>> s_originals;

void serve(const std::string& path, const std::shared_ptr<const std::vector<std::byte>>& bytes)
{
    static const REL::Relocation<RegisterPathFn> fn {REL::RelocationID(68491, 69845)};
    RE::BSTSmartPointer<RE::BSResource::Stream> stream(new MemoryStream(path, bytes));
    std::ignore = fn(path.c_str(), stream);
}

// Serves `path` with the bytes `source` has now (the original of `source` when it is served too).
std::string serveFrom(const std::string& pathIn, const std::string& sourceIn, bool isNew)
{
    const auto path = lower(pathIn);
    const auto source = lower(sourceIn);
    if (!s_originals.contains(path)) {
        std::vector<std::byte> original;
        if (!readAll(path, original) && !isNew) {
            return "cannot read original " + path;
        }
        s_originals.emplace(path, std::make_shared<const std::vector<std::byte>>(std::move(original)));
    }
    std::shared_ptr<const std::vector<std::byte>> bytes;
    if (const auto found = s_originals.find(source); found != s_originals.end()) {
        bytes = found->second;
    } else {
        std::vector<std::byte> read;
        if (!readAll(source, read)) {
            return "cannot read source " + source;
        }
        bytes = std::make_shared<const std::vector<std::byte>>(std::move(read));
    }
    serve(path, bytes);
    return std::format("served {} with {} ({} bytes)", path, source, bytes->size());
}

std::string dumpTo(const std::string& path, const std::string& file)
{
    std::vector<std::byte> bytes;
    if (!readAll(lower(path), bytes)) {
        return "dump: cannot read " + path;
    }
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return std::format("dumped {} ({} bytes)", path, bytes.size());
}

std::string serveFile(const std::string& pathIn, const std::string& file)
{
    const auto path = lower(pathIn);
    if (!s_originals.contains(path)) {
        std::vector<std::byte> original;
        if (!readAll(path, original)) {
            return "cannot read original " + path;
        }
        s_originals.emplace(path, std::make_shared<const std::vector<std::byte>>(std::move(original)));
    }
    std::ifstream in(file, std::ios::binary);
    std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (raw.empty()) {
        return "servefile: cannot read " + file;
    }
    auto bytes = std::make_shared<std::vector<std::byte>>(raw.size());
    std::memcpy(bytes->data(), raw.data(), raw.size());
    serve(path, bytes);
    return std::format("served {} from {} ({} bytes)", path, file, raw.size());
}

// Data next to the game's executable, through the file system the game sees (a mod manager's virtual one: a file
// written here lands in MO2's overwrite).
std::filesystem::path dataFolder()
{
    std::wstring executable(32768, L'\0');
    executable.resize(GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size())));
    return std::filesystem::path(executable).parent_path() / "Data";
}

std::string writeLoose(const std::string& path, const std::string& file)
{
    const auto target = dataFolder() / lower(path);
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    std::filesystem::copy_file(file, target, std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        return std::format("writeloose {} failed: {}", path, error.message());
    }
    return std::format("wrote {} ({} bytes)", path, std::filesystem::file_size(target, error));
}

std::string removeLoose(const std::string& path)
{
    const auto meshes = dataFolder() / "meshes";
    auto target = dataFolder() / lower(path);
    std::error_code error;
    if (!std::filesystem::remove(target, error)) {
        return std::format("removeloose {}: no file", path);
    }
    // The folders the write made, once empty; a folder with files stays.
    for (auto folder = target.parent_path(); folder != meshes && folder.has_parent_path(); folder = folder.parent_path()) {
        if (!std::filesystem::is_empty(folder, error) || !std::filesystem::remove(folder, error)) {
            break;
        }
    }
    return "removed " + path;
}

}
// NOLINTEND
