#include <windows.h>

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "IPluginContactModelV2_3_0.h"
#include "PluginContactModelCore.h"

class DummyApiManager : public NApiCore::IApiManager_1_0
{
public:
    void getApiVersion(NApi::tApiMajorVersion& major,
                       NApi::tApiMinorVersion& minor) override
    {
        major = 1;
        minor = 0;
    }

    NApiCore::EApiId getApiId() const override
    {
        return NApiCore::eApiManager;
    }

    bool readOnly() const override
    {
        return true;
    }

    NApiCore::IApi* getApi(NApiCore::EApiId,
                           NApi::tApiMajorVersion,
                           NApi::tApiMinorVersion) override
    {
        return nullptr;
    }

    void release(NApiCore::IApi*) override
    {
    }
};

static std::string fullPath(const char* path)
{
    const DWORD required = GetFullPathNameA(path, 0, nullptr, nullptr);
    if (required == 0)
    {
        return path;
    }

    std::vector<char> buffer(required);
    if (GetFullPathNameA(path, required, buffer.data(), nullptr) == 0)
    {
        return path;
    }

    return buffer.data();
}

int main(int argc, char* argv[])
{
    if (argc != 3)
    {
        std::cerr << "Usage: " << argv[0] << " <plugin.dll> <jkr_prefs.txt>\n";
        return 64;
    }

    const char* dllPath = argv[1];
    const char* prefPath = argv[2];
    std::cout << "DLL under test: " << fullPath(dllPath) << "\n";
    std::cout << "Preferences under test: " << fullPath(prefPath) << "\n";
    std::cout.flush();

    HMODULE module = LoadLibraryA(dllPath);
    if (!module)
    {
        std::cerr << "LoadLibrary failed: " << GetLastError() << "\n";
        return 1;
    }

    auto getInstance = reinterpret_cast<NApiCm::IPluginContactModel* (*)()>(
        GetProcAddress(module, "GETCMINSTANCE"));
    auto releaseInstance = reinterpret_cast<void (*)(NApiCm::IPluginContactModel*)>(
        GetProcAddress(module, "RELEASECMINSTANCE"));

    if (!getInstance || !releaseInstance)
    {
        std::cerr << "Failed to resolve plugin exports.\n";
        FreeLibrary(module);
        return 2;
    }

    NApiCm::IPluginContactModel* base = getInstance();
    auto* plugin = dynamic_cast<NApiCm::IPluginContactModelV2_3_0*>(base);
    if (!plugin)
    {
        std::cerr << "Plugin is not IPluginContactModelV2_3_0.\n";
        releaseInstance(base);
        FreeLibrary(module);
        return 3;
    }

    char prefFileName[NApi::FILE_PATH_MAX_LENGTH];
    std::memset(prefFileName, 0, sizeof(prefFileName));
    plugin->getPreferenceFileName(prefFileName);

    char customMsg[NApi::ERROR_MSG_MAX_LENGTH];
    std::memset(customMsg, 0, sizeof(customMsg));

    DummyApiManager apiManager;
    const bool ok = plugin->setup(apiManager, prefPath, customMsg);

    std::cout << "getPreferenceFileName: " << prefFileName << "\n";
    std::cout << "setup returned: " << (ok ? "true" : "false") << "\n";
    std::cout << "customMsg: " << customMsg << "\n";

    const bool preferenceNameOk = std::strcmp(prefFileName, "jkr_prefs.txt") == 0;
    std::cout << (preferenceNameOk ? "PASS: " : "FAIL: ")
              << "plugin declares jkr_prefs.txt\n";
    std::cout << (ok ? "PASS: " : "FAIL: ") << "plugin setup succeeds\n";
    std::cout.flush();

    releaseInstance(base);
    FreeLibrary(module);
    return ok && preferenceNameOk ? 0 : 4;
}
