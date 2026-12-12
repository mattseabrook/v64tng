#include "assets.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <mutex>
#include <unordered_map>

namespace {

std::filesystem::path chooseDefaultRoot()
{
    const auto current = std::filesystem::current_path();
    if (std::filesystem::exists(current / "SCRIPT.GRV"))
        return current;
    if (std::filesystem::is_directory(current / "T7G"))
        return current / "T7G";
    return current;
}

std::filesystem::path g_assetRoot = chooseDefaultRoot();
std::mutex assetIndexMutex;
std::unordered_map<std::string, std::filesystem::path> assetIndex;
std::unordered_map<std::string, std::filesystem::path> exactAssetIndex;
bool assetIndexReady = false;

std::string lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

} // namespace

const std::filesystem::path& assetRoot()
{
    return g_assetRoot;
}

void setAssetRoot(const std::filesystem::path& root)
{
    if (!std::filesystem::is_directory(root))
        throw std::runtime_error("Asset root is not a directory: " + root.string());
    std::lock_guard lock(assetIndexMutex);
    g_assetRoot = std::filesystem::absolute(root);
    assetIndex.clear();
    exactAssetIndex.clear();
    assetIndexReady = false;
}

std::filesystem::path assetPath(const std::filesystem::path& relative)
{
    if (relative.is_absolute())
        return relative;
    std::lock_guard lock(assetIndexMutex);
    const auto direct = g_assetRoot / relative;
    if (!assetIndexReady)
    {
        for (const auto &item : std::filesystem::directory_iterator(g_assetRoot))
            if (item.is_regular_file())
            {
                exactAssetIndex.try_emplace(item.path().filename().string(), item.path());
                assetIndex.try_emplace(lower(item.path().filename().string()), item.path());
            }
        assetIndexReady = true;
    }
    if (!relative.has_parent_path())
    {
        if (const auto exact = exactAssetIndex.find(relative.string()); exact != exactAssetIndex.end())
            return exact->second;
        if (const auto found = assetIndex.find(lower(relative.string())); found != assetIndex.end())
            return found->second;
        // Permit newly created exact-case files without rebuilding the index.
        return direct;
    }
    if (std::filesystem::exists(direct))
        return direct;
    if (const auto found = assetIndex.find(lower(relative.filename().string())); found != assetIndex.end())
        return found->second;
    return direct;
}
