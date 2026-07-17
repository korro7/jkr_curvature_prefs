#include "CGeometryCurvatureList.h"

#include <algorithm>
#include <cmath>

CGeometryCurvatureList::SDefinition::SDefinition()
    : mode(eAutomatic), meanCurvature(0.0),
      firstPrincipalCurvature(0.0), secondPrincipalCurvature(0.0)
{
}

void CGeometryCurvatureList::clear()
{
    m_definitions.clear();
}

bool CGeometryCurvatureList::addAutomatic(const std::string& geometryName)
{
    return addAutomatic(
        geometryName, NJkrCurvature::SCurvatureBuildOptions());
}

bool CGeometryCurvatureList::addAutomatic(
    const std::string& geometryName,
    const NJkrCurvature::SCurvatureBuildOptions& options)
{
    if (geometryName.empty() || m_definitions.find(geometryName) !=
                                m_definitions.end() ||
        !std::isfinite(options.featureAngleDegrees) ||
        options.featureAngleDegrees <= 0.0 ||
        options.featureAngleDegrees > 180.0)
    {
        return false;
    }

    SDefinition definition;
    definition.mode = eAutomatic;
    definition.automaticOptions = options;
    m_definitions.insert(std::make_pair(geometryName, definition));
    return true;
}

bool CGeometryCurvatureList::addExplicit(
    const std::string& geometryName,
    double firstPrincipalCurvature,
    double secondPrincipalCurvature)
{
    if (geometryName.empty() ||
        !std::isfinite(firstPrincipalCurvature) ||
        !std::isfinite(secondPrincipalCurvature) ||
        m_definitions.find(geometryName) != m_definitions.end())
    {
        return false;
    }

    SDefinition definition;
    definition.mode = eExplicit;
    definition.firstPrincipalCurvature = std::max(
        firstPrincipalCurvature, secondPrincipalCurvature);
    definition.secondPrincipalCurvature = std::min(
        firstPrincipalCurvature, secondPrincipalCurvature);
    definition.meanCurvature = 0.5 *
        (firstPrincipalCurvature + secondPrincipalCurvature);
    if (!std::isfinite(definition.meanCurvature))
    {
        return false;
    }
    m_definitions.insert(std::make_pair(geometryName, definition));
    return true;
}

bool CGeometryCurvatureList::getDefinition(
    const std::string& geometryName,
    SDefinition& definition) const
{
    const std::map<std::string, SDefinition>::const_iterator found =
        m_definitions.find(geometryName);
    if (found == m_definitions.end())
    {
        return false;
    }

    definition = found->second;
    return true;
}
