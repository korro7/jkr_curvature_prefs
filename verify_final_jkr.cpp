#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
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

    NApiCore::EApiId getApiId() const override { return NApiCore::eApiManager; }
    bool readOnly() const override { return false; }
    NApiCore::IApi* getApi(NApiCore::EApiId,
                           NApi::tApiMajorVersion,
                           NApi::tApiMinorVersion) override { return 0; }
    void release(NApiCore::IApi*) override {}
};

class DummyCustomPropertyData : public NApiCore::ICustomPropertyDataApi_1_0
{
public:
    void add(const std::string& name, unsigned int count = 1)
    {
        m_values[name] = std::vector<double>(count, 0.0);
        m_deltas[name] = std::vector<double>(count, 0.0);
    }

    void commit()
    {
        for (std::map<std::string, std::vector<double> >::iterator it = m_values.begin();
             it != m_values.end(); ++it)
        {
            std::vector<double>& delta = m_deltas[it->first];
            for (unsigned int i = 0; i < it->second.size(); ++i)
            {
                it->second[i] += delta[i];
                delta[i] = 0.0;
            }
        }
    }

    double value(const std::string& name, unsigned int element = 0) const
    {
        std::map<std::string, std::vector<double> >::const_iterator it =
            m_values.find(name);
        return it != m_values.end() && element < it->second.size()
            ? it->second[element]
            : 0.0;
    }

    double effectiveValue(const std::string& name, unsigned int element = 0) const
    {
        std::map<std::string, std::vector<double> >::const_iterator valueIt =
            m_values.find(name);
        std::map<std::string, std::vector<double> >::const_iterator deltaIt =
            m_deltas.find(name);
        return valueIt != m_values.end() && deltaIt != m_deltas.end() &&
               element < valueIt->second.size()
            ? valueIt->second[element] + deltaIt->second[element]
            : 0.0;
    }

    void poisonDelta(const std::string& name, unsigned int element, double value)
    {
        std::map<std::string, std::vector<double> >::iterator it =
            m_deltas.find(name);
        if (it != m_deltas.end() && element < it->second.size())
        {
            it->second[element] = value;
        }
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

    bool readOnly() const override { return false; }
    NApiCore::IApi* getManager(NApi::tApiMajorVersion,
                               NApi::tApiMinorVersion) override { return 0; }
    const double* getValue(unsigned int) override { return 0; }
    double* getDelta(unsigned int) override { return 0; }
    bool hasData(unsigned int) override { return false; }

    const double* getValue(const char* name) override
    {
        std::map<std::string, std::vector<double> >::iterator it = m_values.find(name);
        return it == m_values.end() ? 0 : &it->second[0];
    }

    double* getDelta(const char* name) override
    {
        std::map<std::string, std::vector<double> >::iterator it = m_deltas.find(name);
        return it == m_deltas.end() ? 0 : &it->second[0];
    }

    bool hasData(const char* name) override
    {
        return m_values.find(name) != m_values.end();
    }

private:
    std::map<std::string, std::vector<double> > m_values;
    std::map<std::string, std::vector<double> > m_deltas;
};

struct CaseInput
{
    CaseInput()
        : physicalRadius(3.0), contactRadius(3.0), physicalOverlap(1.0e-4),
          contactOverlap(1.0e-4), timestep(1.0e-5), staticFriction(0.5),
          rollingFriction(0.1), tangentialOverlapY(0.0), contactVelocityX(0.0),
          contactVelocityY(0.0), angularVelocityY(0.0),
          secondPhysicalRadius(3.0), secondMass(1.0e8),
          secondMoment(1.0e8) {}

    double physicalRadius;
    double contactRadius;
    double physicalOverlap;
    double contactOverlap;
    double timestep;
    double staticFriction;
    double rollingFriction;
    double tangentialOverlapY;
    double contactVelocityX;
    double contactVelocityY;
    double angularVelocityY;
    double secondPhysicalRadius;
    double secondMass;
    double secondMoment;
};

struct CaseResult
{
    NApi::ECalculateResult calculateResult;
    bool ok;
    double normal[3];
    double unsymNormal[3];
    double tangential[3];
    double unsymTangential[3];
    double torque1[3];
    double unsymTorque1[3];
    double torque2[3];
    double unsymTorque2[3];
    double tangentialOverlap[3];
    double rollingDisplacement[3];
    double chargeMoved;
    double tangentialOverlapY;
    double rollingDisplacementY;
};

static double magnitude(const double vector[3])
{
    return std::sqrt(vector[0] * vector[0] + vector[1] * vector[1] +
                     vector[2] * vector[2]);
}

static bool finiteResult(const CaseResult& result)
{
    for (int i = 0; i < 3; ++i)
    {
        if (!std::isfinite(result.normal[i]) ||
            !std::isfinite(result.unsymNormal[i]) ||
            !std::isfinite(result.tangential[i]) ||
            !std::isfinite(result.unsymTangential[i]) ||
            !std::isfinite(result.torque1[i]) ||
            !std::isfinite(result.unsymTorque1[i]) ||
            !std::isfinite(result.torque2[i]) ||
            !std::isfinite(result.unsymTorque2[i]) ||
            !std::isfinite(result.tangentialOverlap[i]) ||
            !std::isfinite(result.rollingDisplacement[i]))
        {
            return false;
        }
    }
    return std::isfinite(result.chargeMoved) &&
           std::isfinite(result.tangentialOverlapY) &&
           std::isfinite(result.rollingDisplacementY);
}

static bool finiteZeroFailureResult(const CaseResult& result)
{
    if (!finiteResult(result) ||
        result.tangentialOverlapY != 0.0 ||
        result.rollingDisplacementY != 0.0)
    {
        return false;
    }

    for (int i = 0; i < 3; ++i)
    {
        if (result.normal[i] != 0.0 ||
            result.unsymNormal[i] != 0.0 ||
            result.tangential[i] != 0.0 ||
            result.unsymTangential[i] != 0.0 ||
            result.torque1[i] != 0.0 ||
            result.unsymTorque1[i] != 0.0 ||
            result.torque2[i] != 0.0 ||
            result.unsymTorque2[i] != 0.0 ||
            result.tangentialOverlap[i] != 0.0 ||
            result.rollingDisplacement[i] != 0.0)
        {
            return false;
        }
    }
    return result.chargeMoved == 0.0;
}

static bool clearedContactData(const DummyCustomPropertyData& properties)
{
    static const char* scalarNames[] = {
        "JKR Contact State",
        "JKR Actual Tangential Force",
        "JKR Tangential Force Limit",
        "JKR Repulsive Normal Force",
        "JKR Adhesive Normal Force",
        "JKR Net Normal Force",
        "JKR Contact Patch Radius",
        "JKR Contact Slip Speed",
        "JKR Rolling Torque",
        "JKR Rolling Torque Limit"
    };
    for (unsigned int i = 0; i < sizeof(scalarNames) / sizeof(scalarNames[0]); ++i)
    {
        const double value = properties.effectiveValue(scalarNames[i]);
        if (!std::isfinite(value) || value != 0.0)
        {
            return false;
        }
    }
    for (unsigned int element = 0; element < 3; ++element)
    {
        const double value = properties.effectiveValue(
            "JKR Rolling Displacement", element);
        if (!std::isfinite(value) || value != 0.0)
        {
            return false;
        }
    }
    return true;
}

static bool nearlyEqual(double first, double second, double relativeTolerance)
{
    const double scale = std::max(1.0, std::max(std::fabs(first), std::fabs(second)));
    return std::fabs(first - second) <= relativeTolerance * scale;
}

static DummyCustomPropertyData makeContactProperties()
{
    DummyCustomPropertyData properties;
    properties.add("JKR Contact State");
    properties.add("JKR Rolling Displacement", 3);
    properties.add("JKR Actual Tangential Force");
    properties.add("JKR Tangential Force Limit");
    properties.add("JKR Repulsive Normal Force");
    properties.add("JKR Adhesive Normal Force");
    properties.add("JKR Net Normal Force");
    properties.add("JKR Contact Patch Radius");
    properties.add("JKR Contact Slip Speed");
    properties.add("JKR Rolling Torque");
    properties.add("JKR Rolling Torque Limit");
    return properties;
}

static DummyCustomPropertyData makeGeometryProperties()
{
    DummyCustomPropertyData properties;
    properties.add("Adhesion");
    properties.add("Friction");
    return properties;
}

static CaseResult runCase(NApiCm::IPluginContactModelV2_3_0* plugin,
                          DummyCustomPropertyData& contactProperties,
                          DummyCustomPropertyData& geometryProperties,
                          const CaseInput& input)
{
    double tangentialPhysicalOverlapX = 0.0;
    double tangentialPhysicalOverlapY = input.tangentialOverlapY;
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
    const double orientation[9] = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};

    const NApi::ECalculateResult calculateResult = plugin->calculateForce(
        0, 0.0, input.timestep,
        1, "particle", 1.0, 2500.0, 1.0, 0,
        0.4, 0.4, 0.4, 1.0e6, 0.25,
        input.contactRadius, input.physicalRadius,
        0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
        input.contactVelocityX, input.contactVelocityY, 0.0,
        0.0, 0.0, 0.0,
        0.0, input.angularVelocityY, 0.0,
        0.0, 0.0, orientation, 0,
        false,
        2, "blade", input.secondMass, 2500.0, 1.0e8, 0,
        input.secondMoment, input.secondMoment, input.secondMoment, 1.0,
        1.0e6, 0.25, input.contactRadius, input.secondPhysicalRadius,
        input.physicalRadius, 0.0, 0.0,
        input.physicalRadius, 0.0, 0.0,
        0.0, 0.0, 0.0,
        0.0, 0.0, 0.0,
        0.0, 0.0, 0.0,
        0.0, 0.0, orientation, &geometryProperties,
        &contactProperties, 0,
        0.5, input.staticFriction, input.rollingFriction,
        input.physicalRadius, 0.0, 0.0,
        input.contactOverlap, input.physicalOverlap,
        tangentialPhysicalOverlapX, tangentialPhysicalOverlapY,
        tangentialPhysicalOverlapZ,
        calculatedNormalForceX, calculatedNormalForceY, calculatedNormalForceZ,
        calculatedUnsymNormalForceX, calculatedUnsymNormalForceY,
        calculatedUnsymNormalForceZ,
        calculatedTangentialForceX, calculatedTangentialForceY,
        calculatedTangentialForceZ,
        calculatedUnsymTangentialForceX, calculatedUnsymTangentialForceY,
        calculatedUnsymTangentialForceZ,
        calculatedElem1AdditionalTorqueX, calculatedElem1AdditionalTorqueY,
        calculatedElem1AdditionalTorqueZ,
        calculatedElem1UnsymAdditionalTorqueX,
        calculatedElem1UnsymAdditionalTorqueY,
        calculatedElem1UnsymAdditionalTorqueZ,
        calculatedElem2AdditionalTorqueX, calculatedElem2AdditionalTorqueY,
        calculatedElem2AdditionalTorqueZ,
        calculatedElem2UnsymAdditionalTorqueX,
        calculatedElem2UnsymAdditionalTorqueY,
        calculatedElem2UnsymAdditionalTorqueZ,
        calculatedChargeMovedToElem1);

    CaseResult result;
    result.calculateResult = calculateResult;
    result.ok = calculateResult == NApi::eSuccess;
    result.normal[0] = calculatedNormalForceX;
    result.normal[1] = calculatedNormalForceY;
    result.normal[2] = calculatedNormalForceZ;
    result.unsymNormal[0] = calculatedUnsymNormalForceX;
    result.unsymNormal[1] = calculatedUnsymNormalForceY;
    result.unsymNormal[2] = calculatedUnsymNormalForceZ;
    result.tangential[0] = calculatedTangentialForceX;
    result.tangential[1] = calculatedTangentialForceY;
    result.tangential[2] = calculatedTangentialForceZ;
    result.unsymTangential[0] = calculatedUnsymTangentialForceX;
    result.unsymTangential[1] = calculatedUnsymTangentialForceY;
    result.unsymTangential[2] = calculatedUnsymTangentialForceZ;
    result.torque1[0] = calculatedElem1AdditionalTorqueX;
    result.torque1[1] = calculatedElem1AdditionalTorqueY;
    result.torque1[2] = calculatedElem1AdditionalTorqueZ;
    result.unsymTorque1[0] = calculatedElem1UnsymAdditionalTorqueX;
    result.unsymTorque1[1] = calculatedElem1UnsymAdditionalTorqueY;
    result.unsymTorque1[2] = calculatedElem1UnsymAdditionalTorqueZ;
    result.torque2[0] = calculatedElem2AdditionalTorqueX;
    result.torque2[1] = calculatedElem2AdditionalTorqueY;
    result.torque2[2] = calculatedElem2AdditionalTorqueZ;
    result.unsymTorque2[0] = calculatedElem2UnsymAdditionalTorqueX;
    result.unsymTorque2[1] = calculatedElem2UnsymAdditionalTorqueY;
    result.unsymTorque2[2] = calculatedElem2UnsymAdditionalTorqueZ;
    result.tangentialOverlap[0] = tangentialPhysicalOverlapX;
    result.tangentialOverlap[1] = tangentialPhysicalOverlapY;
    result.tangentialOverlap[2] = tangentialPhysicalOverlapZ;
    for (unsigned int element = 0; element < 3; ++element)
    {
        result.rollingDisplacement[element] = contactProperties.effectiveValue(
            "JKR Rolling Displacement", element);
    }
    result.chargeMoved = calculatedChargeMovedToElem1;
    result.tangentialOverlapY = tangentialPhysicalOverlapY;
    result.rollingDisplacementY = result.rollingDisplacement[1];
    return result;
}

static double criticalSeparation(double radius, double surfaceEnergy)
{
    const double youngs = 2.0 * 1.25 * 1.0e6;
    const double equivalentYoungs = 1.0 /
        (2.0 * (1.0 - 0.25 * 0.25) / youngs);
    const double cutoffPatch = std::cbrt(
        9.0 * 3.14159265358979323846 * surfaceEnergy * radius * radius *
        (0.75 - 1.0 / std::sqrt(2.0)) / (2.0 * equivalentYoungs));
    return cutoffPatch * cutoffPatch / radius -
        std::sqrt(4.0 * 3.14159265358979323846 * surfaceEnergy * cutoffPatch /
                  equivalentYoungs);
}

int main(int argc, char* argv[])
{
    if (argc != 3)
    {
        std::cerr << "Usage: " << (argc > 0 ? argv[0] : "verify_final_jkr")
                  << " <plugin-dll> <preferences-file>\n";
        return 2;
    }

    const char* dllPath = argv[1];
    const char* prefPath = argv[2];
    std::ostream& log = std::cout;
    int failures = 0;

    log << "DLL path: " << dllPath << "\n";
    log << "Preferences path: " << prefPath << "\n";

    const auto check = [&](bool condition, const std::string& description)
    {
        log << (condition ? "PASS " : "FAIL ") << description << "\n";
        if (!condition)
        {
            ++failures;
        }
    };

    HMODULE module = LoadLibraryA(dllPath);
    check(module != 0, "Release DLL loads");
    if (module == 0)
    {
        log << "LoadLibrary error=" << GetLastError() << "\n";
        return 1;
    }

    NApiCm::IPluginContactModel* (*getInstance)() =
        reinterpret_cast<NApiCm::IPluginContactModel* (*)()>(
            GetProcAddress(module, "GETCMINSTANCE"));
    void (*releaseInstance)(NApiCm::IPluginContactModel*) =
        reinterpret_cast<void (*)(NApiCm::IPluginContactModel*)>(
            GetProcAddress(module, "RELEASECMINSTANCE"));
    check(getInstance != 0 && releaseInstance != 0, "Plugin exports resolve");
    if (getInstance == 0 || releaseInstance == 0)
    {
        FreeLibrary(module);
        return 1;
    }

    NApiCm::IPluginContactModel* base = getInstance();
    NApiCm::IPluginContactModelV2_3_0* plugin =
        dynamic_cast<NApiCm::IPluginContactModelV2_3_0*>(base);
    check(plugin != 0, "Plugin implements API V2_3_0");
    if (plugin == 0)
    {
        releaseInstance(base);
        FreeLibrary(module);
        return 1;
    }

    DummyApiManager apiManager;
    char customMessage[NApi::ERROR_MSG_MAX_LENGTH] = {0};
    check(plugin->setup(apiManager, prefPath, customMessage),
          "setup reads jkr_prefs.txt");
    check(plugin->getNumberOfRequiredProperties(NApi::eContact) == 11,
          "all contact history and diagnostics are registered");

    CaseInput shellInput;
    shellInput.contactRadius = 3.01;
    shellInput.physicalOverlap = -0.009;
    shellInput.contactOverlap = 0.001;
    DummyCustomPropertyData shellContact = makeContactProperties();
    DummyCustomPropertyData shellGeometry = makeGeometryProperties();
    const CaseResult shellResult = runCase(plugin, shellContact, shellGeometry, shellInput);
    check(shellResult.ok && finiteResult(shellResult),
          "Physical=3 Contact=3.01 shell-only call is finite");
    check(magnitude(shellResult.normal) == 0.0 &&
          shellContact.effectiveValue("JKR Contact State") == 0.0,
          "first approach at physical overlap -0.009 has zero force");

    CaseInput physicalOnly;
    physicalOnly.contactRadius = 3.0;
    DummyCustomPropertyData physicalContact = makeContactProperties();
    DummyCustomPropertyData physicalGeometry = makeGeometryProperties();
    const CaseResult physicalResult = runCase(plugin, physicalContact,
                                               physicalGeometry, physicalOnly);

    CaseInput expanded = physicalOnly;
    expanded.contactRadius = 3.01;
    expanded.contactOverlap = 0.0101;
    DummyCustomPropertyData expandedContact = makeContactProperties();
    DummyCustomPropertyData expandedGeometry = makeGeometryProperties();
    const CaseResult expandedResult = runCase(plugin, expandedContact,
                                               expandedGeometry, expanded);
    check(nearlyEqual(magnitude(physicalResult.normal),
                      magnitude(expandedResult.normal), 1.0e-11) &&
          nearlyEqual(physicalContact.effectiveValue("JKR Contact Patch Radius"),
                      expandedContact.effectiveValue("JKR Contact Patch Radius"),
                      1.0e-11),
          "contact radius does not change force or JKR patch");

    DummyCustomPropertyData historyContact = makeContactProperties();
    DummyCustomPropertyData historyGeometry = makeGeometryProperties();
    CaseInput load = expanded;
    const CaseResult loadResult = runCase(plugin, historyContact, historyGeometry, load);
    historyContact.commit();
    historyGeometry.commit();
    check(magnitude(loadResult.normal) > 0.0 &&
          historyContact.value("JKR Contact State") > 0.5,
          "physical contact establishes JKR history");

    const double separationLimit = criticalSeparation(3.0, 0.09);
    CaseInput unload = expanded;
    unload.physicalOverlap = 0.5 * separationLimit;
    unload.contactOverlap = 0.01 + unload.physicalOverlap;
    const CaseResult unloadResult = runCase(plugin, historyContact, historyGeometry, unload);
    historyContact.commit();
    check(magnitude(unloadResult.normal) > 0.0 &&
          historyContact.value("JKR Contact State") > 0.5,
          "established JKR contact carries force at negative physical overlap");

    CaseInput broken = unload;
    broken.physicalOverlap = 1.01 * separationLimit;
    broken.contactOverlap = 0.01 + broken.physicalOverlap;
    const CaseResult brokenResult = runCase(plugin, historyContact, historyGeometry, broken);
    historyContact.commit();
    check(brokenResult.ok && magnitude(brokenResult.normal) == 0.0 &&
          historyContact.value("JKR Contact State") == 0.0,
          "theoretical JKR separation remains a successful clean break");

    CaseInput sliding = expanded;
    sliding.tangentialOverlapY = 1.0;
    DummyCustomPropertyData slidingContact = makeContactProperties();
    DummyCustomPropertyData slidingGeometry = makeGeometryProperties();
    const CaseResult slidingResult = runCase(plugin, slidingContact,
                                              slidingGeometry, sliding);
    const double actualTangential = magnitude(slidingResult.tangential);
    const double tangentialLimit =
        slidingContact.effectiveValue("JKR Tangential Force Limit");
    check(actualTangential > 0.0 && actualTangential <= tangentialLimit * (1.0 + 1.0e-12),
          "final tangential force is capped by the JKR repulsive limit");
    check(nearlyEqual(slidingGeometry.effectiveValue("Friction"),
                      actualTangential, 1.0e-12),
          "geometry Friction exports actual force, not capacity");

    CaseInput tangentialDamping = expanded;
    tangentialDamping.contactVelocityY = 0.01;
    DummyCustomPropertyData tangentialDampingContact = makeContactProperties();
    DummyCustomPropertyData tangentialDampingGeometry = makeGeometryProperties();
    const CaseResult tangentialDampingResult = runCase(
        plugin, tangentialDampingContact, tangentialDampingGeometry,
        tangentialDamping);

    CaseInput dampedSliding = tangentialDamping;
    dampedSliding.tangentialOverlapY = 1.0;
    DummyCustomPropertyData dampedSlidingContact = makeContactProperties();
    DummyCustomPropertyData dampedSlidingGeometry = makeGeometryProperties();
    const CaseResult dampedSlidingResult = runCase(
        plugin, dampedSlidingContact, dampedSlidingGeometry, dampedSliding);
    const int dampedSlidingState = static_cast<int>(
        dampedSlidingContact.effectiveValue("JKR Contact State"));
    dampedSlidingContact.commit();
    dampedSlidingGeometry.commit();

    CaseInput tangentialReplay = expanded;
    tangentialReplay.tangentialOverlapY =
        dampedSlidingResult.tangentialOverlapY;
    const CaseResult tangentialReplayResult = runCase(
        plugin, dampedSlidingContact, dampedSlidingGeometry,
        tangentialReplay);
    const double expectedTangentialReplay =
        dampedSlidingResult.tangential[1] -
        tangentialDampingResult.tangential[1];
    check((dampedSlidingState & 2) != 0 &&
          std::fabs(tangentialDampingResult.tangential[1]) > 0.0 &&
          std::fabs(tangentialDampingResult.tangential[1]) <
              std::fabs(dampedSlidingResult.tangential[1]),
          "tangential history regression uses nonzero sub-limit damping");
    check(nearlyEqual(tangentialReplayResult.tangential[1],
                      expectedTangentialReplay, 1.0e-11),
          "tangential slip history subtracts damping before multi-step replay");

    CaseInput rolling = expanded;
    rolling.timestep = 1.0e-3;
    rolling.angularVelocityY = 1.0;
    DummyCustomPropertyData rollingContact = makeContactProperties();
    DummyCustomPropertyData rollingGeometry = makeGeometryProperties();
    const CaseResult rollingResult = runCase(plugin, rollingContact,
                                              rollingGeometry, rolling);
    const double rollingTorque = magnitude(rollingResult.torque1);
    const double rollingLimit =
        rollingContact.effectiveValue("JKR Rolling Torque Limit");
    check(rollingTorque > 0.0 && rollingTorque <= rollingLimit * (1.0 + 1.0e-12),
          "history rolling torque is nonzero and limited");
    check(rollingResult.torque1[1] < 0.0 &&
          nearlyEqual(rollingResult.torque1[1], -rollingResult.torque2[1], 1.0e-12),
          "rolling torque opposes motion and reaction torque is balanced");

    // The normal force used by this model is
    // F(a) = 4 E* a^3 / (3 R*) - 4 sqrt(pi gamma E* a^3).
    // Its analytical pull-off magnitude is therefore 3 pi gamma R*.  Use a
    // sufficiently large positive overlap so the adhesive branch controls the
    // rolling limit before comparing it with that independently derived scale.
    CaseInput pullOffScale = expanded;
    pullOffScale.physicalOverlap = 1.0e-3;
    pullOffScale.contactOverlap = 0.01 + pullOffScale.physicalOverlap;
    pullOffScale.timestep = 0.0;
    DummyCustomPropertyData pullOffScaleContact = makeContactProperties();
    DummyCustomPropertyData pullOffScaleGeometry = makeGeometryProperties();
    const CaseResult pullOffScaleResult = runCase(
        plugin, pullOffScaleContact, pullOffScaleGeometry, pullOffScale);
    // Match the PI value exported by the legacy EDEM Helpers.h used by the
    // production normal law, so this checks the force scale rather than a
    // sub-nanonewton SDK-constant rounding difference.
    const double pi = 3.141592654;
    const double surfaceEnergy = 0.09;
    const double equivalentRadius = pullOffScale.physicalRadius;
    const double youngs = 2.0 * 1.25 * 1.0e6;
    const double equivalentYoungs = 1.0 /
        (2.0 * (1.0 - 0.25 * 0.25) / youngs);
    const double zeroOverlapPatch = std::cbrt(
        4.0 * pi * surfaceEnergy * equivalentRadius * equivalentRadius /
        equivalentYoungs);
    const double contactPatch = pullOffScaleContact.effectiveValue(
        "JKR Contact Patch Radius");
    const double normalLawPullOff =
        3.0 * pi * surfaceEnergy * equivalentRadius;
    const double expectedAdhesiveRollingLimit =
        4.0 * normalLawPullOff *
        std::pow(contactPatch / zeroOverlapPatch, 1.5) *
        pullOffScale.rollingFriction * equivalentRadius;
    const double coulombRollingLimit =
        pullOffScale.rollingFriction * equivalentRadius *
        pullOffScaleContact.effectiveValue("JKR Repulsive Normal Force");
    const double measuredPullOffRollingLimit =
        pullOffScaleContact.effectiveValue("JKR Rolling Torque Limit");
    check(pullOffScaleResult.ok && expectedAdhesiveRollingLimit > 0.0 &&
          expectedAdhesiveRollingLimit < coulombRollingLimit,
          "pull-off scale fixture selects the adhesive rolling-limit branch");
    check(nearlyEqual(measuredPullOffRollingLimit,
                      expectedAdhesiveRollingLimit, 1.0e-11),
          "rolling limit uses the 3*pi*gamma*R pull-off of the normal law");

    CaseInput rollingDamping = expanded;
    rollingDamping.timestep = 0.0;
    rollingDamping.angularVelocityY = 1.0;
    DummyCustomPropertyData rollingDampingContact = makeContactProperties();
    DummyCustomPropertyData rollingDampingGeometry = makeGeometryProperties();
    const CaseResult rollingDampingResult = runCase(
        plugin, rollingDampingContact, rollingDampingGeometry,
        rollingDamping);

    CaseInput dampedRollingSlip = expanded;
    dampedRollingSlip.timestep = 0.1;
    dampedRollingSlip.angularVelocityY = 1.0;
    DummyCustomPropertyData dampedRollingContact = makeContactProperties();
    DummyCustomPropertyData dampedRollingGeometry = makeGeometryProperties();
    const CaseResult dampedRollingResult = runCase(
        plugin, dampedRollingContact, dampedRollingGeometry,
        dampedRollingSlip);
    const int dampedRollingState = static_cast<int>(
        dampedRollingContact.effectiveValue("JKR Contact State"));
    dampedRollingContact.commit();
    dampedRollingGeometry.commit();

    CaseInput rollingReplay = expanded;
    rollingReplay.timestep = 0.0;
    rollingReplay.angularVelocityY = 0.0;
    const CaseResult rollingReplayResult = runCase(
        plugin, dampedRollingContact, dampedRollingGeometry,
        rollingReplay);
    const double expectedRollingReplay =
        dampedRollingResult.torque1[1] - rollingDampingResult.torque1[1];
    check((dampedRollingState & 4) != 0 &&
          std::fabs(rollingDampingResult.torque1[1]) > 0.0 &&
          std::fabs(rollingDampingResult.torque1[1]) <
              std::fabs(dampedRollingResult.torque1[1]),
          "rolling history regression enters slip with nonzero sub-limit damping");
    check(nearlyEqual(rollingReplayResult.torque1[1],
                      expectedRollingReplay, 1.0e-11),
          "rolling slip history subtracts damping before multi-step replay");

    CaseInput invalid = expanded;
    invalid.physicalRadius = 0.0;
    DummyCustomPropertyData invalidContact = makeContactProperties();
    DummyCustomPropertyData invalidGeometry = makeGeometryProperties();
    const CaseResult invalidResult = runCase(plugin, invalidContact,
                                              invalidGeometry, invalid);
    check(invalidResult.ok && finiteResult(invalidResult) &&
          magnitude(invalidResult.normal) == 0.0,
          "invalid radius fails safe without NaN or Inf");

    CaseInput nanContactVelocity = expanded;
    nanContactVelocity.contactVelocityY =
        std::numeric_limits<double>::quiet_NaN();
    DummyCustomPropertyData nanVelocityContact = makeContactProperties();
    DummyCustomPropertyData nanVelocityGeometry = makeGeometryProperties();
    const CaseResult nanVelocityResult = runCase(
        plugin, nanVelocityContact, nanVelocityGeometry, nanContactVelocity);
    check(nanVelocityResult.calculateResult == NApi::eError &&
          finiteZeroFailureResult(nanVelocityResult) &&
          clearedContactData(nanVelocityContact),
          "NaN contact-point velocity returns eError and atomically clears outputs");

    CaseInput infiniteAngularVelocity = expanded;
    infiniteAngularVelocity.angularVelocityY =
        std::numeric_limits<double>::infinity();
    DummyCustomPropertyData infiniteAngularContact = makeContactProperties();
    DummyCustomPropertyData infiniteAngularGeometry = makeGeometryProperties();
    const CaseResult infiniteAngularResult = runCase(
        plugin, infiniteAngularContact, infiniteAngularGeometry,
        infiniteAngularVelocity);
    check(infiniteAngularResult.calculateResult == NApi::eError &&
          finiteZeroFailureResult(infiniteAngularResult) &&
          clearedContactData(infiniteAngularContact),
          "Inf angular velocity returns eError and atomically clears outputs");

    CaseInput nanTangentialHistory = expanded;
    nanTangentialHistory.tangentialOverlapY =
        std::numeric_limits<double>::quiet_NaN();
    DummyCustomPropertyData nanTangentialContact = makeContactProperties();
    DummyCustomPropertyData nanTangentialGeometry = makeGeometryProperties();
    const CaseResult nanTangentialResult = runCase(
        plugin, nanTangentialContact, nanTangentialGeometry,
        nanTangentialHistory);
    check(nanTangentialResult.calculateResult == NApi::eError &&
          finiteZeroFailureResult(nanTangentialResult) &&
          clearedContactData(nanTangentialContact),
          "NaN tangential history returns eError and atomically clears outputs");

    DummyCustomPropertyData corruptRollingContact = makeContactProperties();
    corruptRollingContact.poisonDelta(
        "JKR Rolling Displacement", 1,
        std::numeric_limits<double>::quiet_NaN());
    DummyCustomPropertyData corruptRollingGeometry = makeGeometryProperties();
    const CaseResult corruptRollingResult = runCase(
        plugin, corruptRollingContact, corruptRollingGeometry, expanded);
    check(corruptRollingResult.calculateResult == NApi::eError &&
          finiteZeroFailureResult(corruptRollingResult) &&
          clearedContactData(corruptRollingContact),
          "corrupt rolling delta returns eError and is recoverably reset to zero");

    CaseInput unusedGeometryFields = expanded;
    unusedGeometryFields.secondPhysicalRadius =
        std::numeric_limits<double>::quiet_NaN();
    unusedGeometryFields.secondMass =
        std::numeric_limits<double>::quiet_NaN();
    unusedGeometryFields.secondMoment =
        std::numeric_limits<double>::quiet_NaN();
    DummyCustomPropertyData unusedGeometryContact = makeContactProperties();
    DummyCustomPropertyData unusedGeometryProperties = makeGeometryProperties();
    const CaseResult unusedGeometryResult = runCase(
        plugin, unusedGeometryContact, unusedGeometryProperties,
        unusedGeometryFields);
    check(unusedGeometryResult.ok && finiteResult(unusedGeometryResult) &&
          magnitude(unusedGeometryResult.normal) > 0.0,
          "unused geometry-side particle fields do not cause a false eError");

    DummyCustomPropertyData corruptGeometryContact = makeContactProperties();
    DummyCustomPropertyData corruptGeometryProperties = makeGeometryProperties();
    corruptGeometryProperties.poisonDelta(
        "Friction", 0, std::numeric_limits<double>::quiet_NaN());
    const CaseResult corruptGeometryResult = runCase(
        plugin, corruptGeometryContact, corruptGeometryProperties, expanded);
    check(corruptGeometryResult.calculateResult == NApi::eError &&
          finiteZeroFailureResult(corruptGeometryResult) &&
          clearedContactData(corruptGeometryContact) &&
          corruptGeometryProperties.effectiveValue("Friction") == 0.0,
          "corrupt geometry diagnostic returns eError before atomic accumulation");

    log << "criticalSeparation=" << separationLimit << "\n";
    log << "physical3_contact3.01_initialForce=" << magnitude(shellResult.normal) << "\n";
    log << "contactRadiusIndependentForce=" << magnitude(expandedResult.normal) << "\n";
    log << "actualTangentialForce=" << actualTangential
        << " limit=" << tangentialLimit << "\n";
    log << "rollingTorque=" << rollingTorque << " limit=" << rollingLimit << "\n";
    log << "pullOffScaleRollingLimit=" << measuredPullOffRollingLimit
        << " expected=" << expectedAdhesiveRollingLimit
        << " legacyHalfScale=" << 0.5 * expectedAdhesiveRollingLimit
        << " ratio=" << measuredPullOffRollingLimit /
            expectedAdhesiveRollingLimit
        << " difference=" << measuredPullOffRollingLimit -
            expectedAdhesiveRollingLimit << "\n";
    log << "tangentialDamping=" << tangentialDampingResult.tangential[1]
        << " dampedSlip=" << dampedSlidingResult.tangential[1]
        << " replay=" << tangentialReplayResult.tangential[1]
        << " expectedReplay=" << expectedTangentialReplay << "\n";
    log << "rollingDamping=" << rollingDampingResult.torque1[1]
        << " dampedSlip=" << dampedRollingResult.torque1[1]
        << " replay=" << rollingReplayResult.torque1[1]
        << " expectedReplay=" << expectedRollingReplay << "\n";
    log << "failures=" << failures << "\n";

    releaseInstance(base);
    FreeLibrary(module);
    return failures == 0 ? 0 : 1;
}
