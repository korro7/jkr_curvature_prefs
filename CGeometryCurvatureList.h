#if !defined(cgeometrycurvaturelist_h)
#define cgeometrycurvaturelist_h

#include <map>
#include <string>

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
    };

    void clear();
    bool addAutomatic(const std::string& geometryName);
    bool addExplicit(const std::string& geometryName,
                     double firstPrincipalCurvature,
                     double secondPrincipalCurvature);
    bool getDefinition(const std::string& geometryName,
                       SDefinition& definition) const;

private:
    std::map<std::string, SDefinition> m_definitions;
};

#endif
