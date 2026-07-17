#if !defined(jkrcurvature_h)
#define jkrcurvature_h

#include <vector>

namespace NJkrCurvature
{
    struct CVector3
    {
        CVector3();
        CVector3(double xValue, double yValue, double zValue);

        double x;
        double y;
        double z;
    };

    struct STriangle
    {
        STriangle();
        STriangle(unsigned int first, unsigned int second, unsigned int third);

        unsigned int vertex0;
        unsigned int vertex1;
        unsigned int vertex2;
    };

    struct STriangleCurvature
    {
        STriangleCurvature();

        double meanCurvature;
        double firstPrincipalCurvature;
        double secondPrincipalCurvature;
        double confidence;
        CVector3 normal;
        bool valid;
    };

    struct SCurvatureBuildOptions
    {
        SCurvatureBuildOptions();

        bool separateFeatureEdges;
        double featureAngleDegrees;
    };

    struct SGeometryCurvatureCache
    {
        SGeometryCurvatureCache();

        std::vector<STriangleCurvature> triangles;
        double areaWeightedMeanCurvature;
        double areaWeightedConfidence;
        bool valid;
    };

    bool buildGeometryCurvatureCache(
        const std::vector<CVector3>& vertices,
        const std::vector<STriangle>& triangles,
        SGeometryCurvatureCache& cache);

    bool buildGeometryCurvatureCache(
        const std::vector<CVector3>& vertices,
        const std::vector<STriangle>& triangles,
        const SCurvatureBuildOptions& options,
        SGeometryCurvatureCache& cache);

    bool calculateParticleGeometryEquivalentRadius(
        double particleRadius,
        double geometryMeanCurvature,
        double& equivalentRadius);
}

#endif
