#include <windows.h>

#include <cmath>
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
        return false;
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

class DummyCustomPropertyData : public NApiCore::ICustomPropertyDataApi_1_0
{
public:
    DummyCustomPropertyData()
    {
        adhesionDelta[0] = 0.0;
        frictionDelta[0] = 0.0;
    }

    void getApiVersion(NApi::tApiMajorVersion& major,
                       NApi::tApiMinorVersion& minor) override
    {
        major = 1;
        minor = 0;
    }

    NApiCore::EApiId getApiId() const override
    {
        return NApiCore::eCustomPropertyData;
    }

    bool readOnly() const override
    {
        return false;
    }

    NApiCore::IApi* getManager(NApi::tApiMajorVersion,
                               NApi::tApiMinorVersion) override
    {
        return nullptr;
    }

    const double* getValue(unsigned int) override
    {
        return nullptr;
    }

    const double* getValue(const char*) override
    {
        return nullptr;
    }

    double* getDelta(unsigned int) override
    {
        return nullptr;
    }

    double* getDelta(const char* name) override
    {
        if (std::strcmp(name, "Adhesion") == 0)
        {
            return adhesionDelta;
        }

        if (std::strcmp(name, "Friction") == 0)
        {
            return frictionDelta;
        }

        return nullptr;
    }

    bool hasData(unsigned int) override
    {
        return false;
    }

    bool hasData(const char* name) override
    {
        return std::strcmp(name, "Adhesion") == 0 || std::strcmp(name, "Friction") == 0;
    }

    double adhesionDelta[1];
    double frictionDelta[1];
};

struct ForceResult
{
    bool ok;
    double normalX;
    double normalY;
    double normalZ;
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

static double magnitude(const ForceResult& result)
{
    return std::sqrt(result.normalX * result.normalX +
                     result.normalY * result.normalY +
                     result.normalZ * result.normalZ);
}

static bool isFinite(const ForceResult& result)
{
    return result.ok && std::isfinite(result.normalX) &&
           std::isfinite(result.normalY) && std::isfinite(result.normalZ);
}

static void expect(bool condition, const char* description, int& failures)
{
    std::cout << (condition ? "PASS: " : "FAIL: ") << description << "\n";
    if (!condition)
    {
        ++failures;
    }
}

static void printResult(const char* name, const ForceResult& result)
{
    std::cout << name << " ok=" << result.ok << " normal=("
              << result.normalX << "," << result.normalY << ","
              << result.normalZ << ")\n";
}

static ForceResult runCase(NApiCm::IPluginContactModelV2_3_0* plugin,
                           NApiCore::ICustomPropertyDataApi_1_0* elem2PropData,
                           const char* elem2Type,
                           double elem1ContactRadius,
                           double elem1PhysicalRadius,
                           double elem2ContactRadius,
                           double elem2PhysicalRadius,
                           double normalContactOverlap,
                           double normalPhysicalOverlap)
{
    double tangentialPhysicalOverlapX = 0.0;
    double tangentialPhysicalOverlapY = 0.0;
    double tangentialPhysicalOverlapZ = 0.0;
    double calculatedNormalForceX = 0.0;
    double calculatedNormalForceY = 0.0;
    double calculatedNormalForceZ = 0.0;
    double calculatedUnsymNormalForceX = 0.0;
    double calculatedUnsymNormalForceY = 0.0;
    double calculatedUnsymNormalForceZ = 0.0;
    double calculatedTangentialForceX = 0.0;
    double calculatedTangentialForceY = 0.0;
    double calculatedTangentialForceZ = 0.0;
    double calculatedUnsymTangentialForceX = 0.0;
    double calculatedUnsymTangentialForceY = 0.0;
    double calculatedUnsymTangentialForceZ = 0.0;
    double calculatedElem1AdditionalTorqueX = 0.0;
    double calculatedElem1AdditionalTorqueY = 0.0;
    double calculatedElem1AdditionalTorqueZ = 0.0;
    double calculatedElem1UnsymAdditionalTorqueX = 0.0;
    double calculatedElem1UnsymAdditionalTorqueY = 0.0;
    double calculatedElem1UnsymAdditionalTorqueZ = 0.0;
    double calculatedElem2AdditionalTorqueX = 0.0;
    double calculatedElem2AdditionalTorqueY = 0.0;
    double calculatedElem2AdditionalTorqueZ = 0.0;
    double calculatedElem2UnsymAdditionalTorqueX = 0.0;
    double calculatedElem2UnsymAdditionalTorqueY = 0.0;
    double calculatedElem2UnsymAdditionalTorqueZ = 0.0;
    double calculatedChargeMovedToElem1 = 0.0;
    double orientation[9] = {0};

    NApi::ECalculateResult result = plugin->calculateForce(
        0,
        0.0,
        1.0e-5,
        1,
        "particle",
        0.01,
        2500.0,
        1.0,
        0,
        0.0,
        0.0,
        0.0,
        1.0e6,
        0.25,
        elem1ContactRadius,
        elem1PhysicalRadius,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        orientation,
        nullptr,
        false,
        2,
        elem2Type,
        1.0,
        2500.0,
        1.0,
        0,
        0.0,
        0.0,
        0.0,
        1.0,
        1.0e6,
        0.25,
        elem2ContactRadius,
        elem2PhysicalRadius,
        elem1ContactRadius - normalContactOverlap,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        0.0,
        orientation,
        elem2PropData,
        nullptr,
        nullptr,
        0.5,
        0.5,
        0.1,
        elem1ContactRadius,
        0.0,
        0.0,
        normalContactOverlap,
        normalPhysicalOverlap,
        tangentialPhysicalOverlapX,
        tangentialPhysicalOverlapY,
        tangentialPhysicalOverlapZ,
        calculatedNormalForceX,
        calculatedNormalForceY,
        calculatedNormalForceZ,
        calculatedUnsymNormalForceX,
        calculatedUnsymNormalForceY,
        calculatedUnsymNormalForceZ,
        calculatedTangentialForceX,
        calculatedTangentialForceY,
        calculatedTangentialForceZ,
        calculatedUnsymTangentialForceX,
        calculatedUnsymTangentialForceY,
        calculatedUnsymTangentialForceZ,
        calculatedElem1AdditionalTorqueX,
        calculatedElem1AdditionalTorqueY,
        calculatedElem1AdditionalTorqueZ,
        calculatedElem1UnsymAdditionalTorqueX,
        calculatedElem1UnsymAdditionalTorqueY,
        calculatedElem1UnsymAdditionalTorqueZ,
        calculatedElem2AdditionalTorqueX,
        calculatedElem2AdditionalTorqueY,
        calculatedElem2AdditionalTorqueZ,
        calculatedElem2UnsymAdditionalTorqueX,
        calculatedElem2UnsymAdditionalTorqueY,
        calculatedElem2UnsymAdditionalTorqueZ,
        calculatedChargeMovedToElem1);

    ForceResult forceResult;
    forceResult.ok = (result == NApi::eSuccess);
    forceResult.normalX = calculatedNormalForceX;
    forceResult.normalY = calculatedNormalForceY;
    forceResult.normalZ = calculatedNormalForceZ;
    return forceResult;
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
        std::cerr << "Plugin cast failed.\n";
        releaseInstance(base);
        FreeLibrary(module);
        return 3;
    }

    DummyApiManager apiManager;
    char customMsg[NApi::ERROR_MSG_MAX_LENGTH];
    std::memset(customMsg, 0, sizeof(customMsg));
    bool setupOk = plugin->setup(apiManager, prefPath, customMsg);
    if (!setupOk)
    {
        std::cerr << "Plugin setup failed: " << customMsg << "\n";
        releaseInstance(base);
        FreeLibrary(module);
        return 4;
    }

    DummyCustomPropertyData propData;

    ForceResult physicalOnly = runCase(plugin, &propData, "blade", 0.005, 0.005, 0.05, 0.05, 1.0e-5, 1.0e-5);
    ForceResult shellOnly = runCase(plugin, &propData, "blade", 0.006, 0.005, 0.051, 0.05, 1.0e-5, -5.0e-6);
    ForceResult shellAndPhysical = runCase(plugin, &propData, "blade", 0.006, 0.005, 0.051, 0.05, 1.5e-5, 5.0e-6);
    ForceResult radius3ShellOnly = runCase(plugin, &propData, "blade", 3.01, 3.0, 3.01, 3.0, 1.0e-3, -9.0e-3);
    ForceResult radius3NearPhysical = runCase(plugin, &propData, "blade", 3.01, 3.0, 3.01, 3.0, 1.01e-2, 1.0e-4);

    printResult("physicalOnly", physicalOnly);
    printResult("shellOnly", shellOnly);
    printResult("shellAndPhysical", shellAndPhysical);
    printResult("radius3ShellOnly", radius3ShellOnly);
    printResult("radius3NearPhysical", radius3NearPhysical);

    int failures = 0;
    expect(isFinite(physicalOnly) && isFinite(shellOnly) &&
           isFinite(shellAndPhysical) && isFinite(radius3ShellOnly) &&
           isFinite(radius3NearPhysical),
           "all contact-radius cases return finite successful results", failures);
    expect(magnitude(physicalOnly) > 0.0,
           "physical overlap produces a contact force", failures);
    expect(magnitude(shellOnly) == 0.0,
           "contact shell alone produces no force on first approach", failures);
    expect(magnitude(shellAndPhysical) > 0.0,
           "physical overlap inside the shell produces a contact force", failures);
    expect(magnitude(radius3ShellOnly) == 0.0,
           "large-radius contact shell alone produces no force", failures);
    expect(magnitude(radius3NearPhysical) > 0.0,
           "large-radius physical overlap produces a contact force", failures);

    releaseInstance(base);
    FreeLibrary(module);
    return failures == 0 ? 0 : 10;
}
