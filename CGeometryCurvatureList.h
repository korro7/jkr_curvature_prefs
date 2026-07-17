#if !defined(cgeometrycurvaturelist_h)
#define cgeometrycurvaturelist_h

#include <map>
#include <string>

#include "JkrCurvature.h"

class CGeometryCurvatureList
{
public:
    enum EMode
    {
        eAutomatic,
        eExplicit
    };

    struct SDefinition
    {
        SDefinition();

        EMode mode;
        double meanCurvature;
        double firstPrincipalCurvature;
        double secondPrincipalCurvature;
        NJkrCurvature::SCurvatureBuildOptions automaticOptions;
    };

    void clear();
    bool addAutomatic(const std::string& geometryName);
    bool addAutomatic(
        const std::string& geometryName,
        const NJkrCurvature::SCurvatureBuildOptions& options);
    bool addExplicit(const std::string& geometryName,
                     double firstPrincipalCurvature,
                     double secondPrincipalCurvature);
    bool getDefinition(const std::string& geometryName,
                       SDefinition& definition) const;

private:
    std::map<std::string, SDefinition> m_definitions;
};

#endif
