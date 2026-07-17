#include "JkrCurvature.h"

#include <algorithm>
#include <cmath>

namespace
{
    const double VECTOR_EPS_SQUARED = 1.0e-30;
    const double MIN_RELATIVE_CURVATURE_FACTOR = 1.0e-6;

    NJkrCurvature::CVector3 add(const NJkrCurvature::CVector3& first,
                               const NJkrCurvature::CVector3& second)
    {
        return NJkrCurvature::CVector3(first.x + second.x,
                                       first.y + second.y,
                                       first.z + second.z);
    }

    NJkrCurvature::CVector3 subtract(const NJkrCurvature::CVector3& first,
                                    const NJkrCurvature::CVector3& second)
    {
        return NJkrCurvature::CVector3(first.x - second.x,
                                       first.y - second.y,
                                       first.z - second.z);
    }

    NJkrCurvature::CVector3 multiply(const NJkrCurvature::CVector3& value,
                                    double scale)
    {
        return NJkrCurvature::CVector3(value.x * scale,
                                       value.y * scale,
                                       value.z * scale);
    }

    double dot(const NJkrCurvature::CVector3& first,
               const NJkrCurvature::CVector3& second)
    {
        return first.x * second.x + first.y * second.y + first.z * second.z;
    }

    NJkrCurvature::CVector3 cross(const NJkrCurvature::CVector3& first,
                                 const NJkrCurvature::CVector3& second)
    {
        return NJkrCurvature::CVector3(
            first.y * second.z - first.z * second.y,
            first.z * second.x - first.x * second.z,
            first.x * second.y - first.y * second.x);
    }

    double lengthSquared(const NJkrCurvature::CVector3& value)
    {
        return dot(value, value);
    }

    double length(const NJkrCurvature::CVector3& value)
    {
        return std::sqrt(lengthSquared(value));
    }

    bool finiteVector(const NJkrCurvature::CVector3& value)
    {
        return std::isfinite(value.x) && std::isfinite(value.y) &&
               std::isfinite(value.z);
    }

    bool normalise(NJkrCurvature::CVector3& value)
    {
        const double vectorLength = length(value);
        if (!std::isfinite(vectorLength) ||
            vectorLength * vectorLength <= VECTOR_EPS_SQUARED)
        {
            value = NJkrCurvature::CVector3();
            return false;
        }

        value = multiply(value, 1.0 / vectorLength);
        return finiteVector(value);
    }

    double cotangent(const NJkrCurvature::CVector3& first,
                     const NJkrCurvature::CVector3& second)
    {
        const double crossLength = length(cross(first, second));
        if (!std::isfinite(crossLength) || crossLength <= 1.0e-15)
        {
            return 0.0;
        }

        const double result = dot(first, second) / crossLength;
        return std::isfinite(result) ? result : 0.0;
    }

    void addWeightedEdge(unsigned int firstIndex,
                         unsigned int secondIndex,
                         double weight,
                         const std::vector<NJkrCurvature::CVector3>& vertices,
                         std::vector<NJkrCurvature::CVector3>& laplacianNumerators)
    {
        const NJkrCurvature::CVector3 difference =
            subtract(vertices[firstIndex], vertices[secondIndex]);
        laplacianNumerators[firstIndex] = add(
            laplacianNumerators[firstIndex], multiply(difference, weight));
        laplacianNumerators[secondIndex] = add(
            laplacianNumerators[secondIndex], multiply(difference, -weight));
    }
}

namespace NJkrCurvature
{
    CVector3::CVector3() : x(0.0), y(0.0), z(0.0)
    {
    }

    CVector3::CVector3(double xValue, double yValue, double zValue)
        : x(xValue), y(yValue), z(zValue)
    {
    }

    STriangle::STriangle() : vertex0(0), vertex1(0), vertex2(0)
    {
    }

    STriangle::STriangle(unsigned int first,
                         unsigned int second,
                         unsigned int third)
        : vertex0(first), vertex1(second), vertex2(third)
    {
    }

    STriangleCurvature::STriangleCurvature()
        : meanCurvature(0.0), normal(), valid(false)
    {
    }

    SGeometryCurvatureCache::SGeometryCurvatureCache()
        : triangles(), areaWeightedMeanCurvature(0.0), valid(false)
    {
    }

    bool buildGeometryCurvatureCache(
        const std::vector<CVector3>& vertices,
        const std::vector<STriangle>& triangles,
        SGeometryCurvatureCache& cache)
    {
        cache = SGeometryCurvatureCache();
        cache.triangles.resize(triangles.size());
        if (vertices.empty() || triangles.empty())
        {
            return false;
        }

        for (std::size_t vertexIndex = 0; vertexIndex < vertices.size();
             ++vertexIndex)
        {
            if (!finiteVector(vertices[vertexIndex]))
            {
                return false;
            }
        }

        std::vector<CVector3> vertexNormalSums(vertices.size());
        std::vector<CVector3> laplacianNumerators(vertices.size());
        std::vector<double> vertexAreas(vertices.size(), 0.0);
        std::vector<double> triangleAreas(triangles.size(), 0.0);

        for (std::size_t triangleIndex = 0;
             triangleIndex < triangles.size(); ++triangleIndex)
        {
            const STriangle& triangle = triangles[triangleIndex];
            if (triangle.vertex0 >= vertices.size() ||
                triangle.vertex1 >= vertices.size() ||
                triangle.vertex2 >= vertices.size() ||
                triangle.vertex0 == triangle.vertex1 ||
                triangle.vertex1 == triangle.vertex2 ||
                triangle.vertex2 == triangle.vertex0)
            {
                continue;
            }

            const CVector3& vertex0 = vertices[triangle.vertex0];
            const CVector3& vertex1 = vertices[triangle.vertex1];
            const CVector3& vertex2 = vertices[triangle.vertex2];
            const CVector3 edge01 = subtract(vertex1, vertex0);
            const CVector3 edge02 = subtract(vertex2, vertex0);
            const CVector3 twiceAreaNormal = cross(edge01, edge02);
            const double twiceArea = length(twiceAreaNormal);
            if (!std::isfinite(twiceArea) || twiceArea <= 1.0e-15)
            {
                continue;
            }

            const double area = 0.5 * twiceArea;
            triangleAreas[triangleIndex] = area;
            STriangleCurvature& triangleResult =
                cache.triangles[triangleIndex];
            triangleResult.normal = multiply(twiceAreaNormal, 1.0 / twiceArea);

            vertexNormalSums[triangle.vertex0] = add(
                vertexNormalSums[triangle.vertex0], twiceAreaNormal);
            vertexNormalSums[triangle.vertex1] = add(
                vertexNormalSums[triangle.vertex1], twiceAreaNormal);
            vertexNormalSums[triangle.vertex2] = add(
                vertexNormalSums[triangle.vertex2], twiceAreaNormal);
            vertexAreas[triangle.vertex0] += area / 3.0;
            vertexAreas[triangle.vertex1] += area / 3.0;
            vertexAreas[triangle.vertex2] += area / 3.0;

            const double cotangent0 = cotangent(
                subtract(vertex1, vertex0), subtract(vertex2, vertex0));
            const double cotangent1 = cotangent(
                subtract(vertex2, vertex1), subtract(vertex0, vertex1));
            const double cotangent2 = cotangent(
                subtract(vertex0, vertex2), subtract(vertex1, vertex2));
            addWeightedEdge(triangle.vertex1, triangle.vertex2, cotangent0,
                            vertices, laplacianNumerators);
            addWeightedEdge(triangle.vertex2, triangle.vertex0, cotangent1,
                            vertices, laplacianNumerators);
            addWeightedEdge(triangle.vertex0, triangle.vertex1, cotangent2,
                            vertices, laplacianNumerators);
        }

        std::vector<double> vertexCurvatures(vertices.size(), 0.0);
        std::vector<bool> validVertices(vertices.size(), false);
        for (std::size_t vertexIndex = 0; vertexIndex < vertices.size();
             ++vertexIndex)
        {
            CVector3 normal = vertexNormalSums[vertexIndex];
            if (!normalise(normal) ||
                !std::isfinite(vertexAreas[vertexIndex]) ||
                vertexAreas[vertexIndex] <= 1.0e-30)
            {
                continue;
            }

            const double meanCurvature = dot(
                laplacianNumerators[vertexIndex], normal) /
                (4.0 * vertexAreas[vertexIndex]);
            if (!std::isfinite(meanCurvature))
            {
                continue;
            }
            vertexCurvatures[vertexIndex] = meanCurvature;
            validVertices[vertexIndex] = true;
        }

        double weightedCurvature = 0.0;
        double validArea = 0.0;
        for (std::size_t triangleIndex = 0;
             triangleIndex < triangles.size(); ++triangleIndex)
        {
            if (triangleAreas[triangleIndex] <= 0.0)
            {
                continue;
            }

            const STriangle& triangle = triangles[triangleIndex];
            double sum = 0.0;
            unsigned int count = 0;
            const unsigned int indices[3] = {
                triangle.vertex0, triangle.vertex1, triangle.vertex2
            };
            for (unsigned int corner = 0; corner < 3; ++corner)
            {
                if (indices[corner] < validVertices.size() &&
                    validVertices[indices[corner]])
                {
                    sum += vertexCurvatures[indices[corner]];
                    ++count;
                }
            }
            if (count == 0)
            {
                continue;
            }

            STriangleCurvature& triangleResult =
                cache.triangles[triangleIndex];
            triangleResult.meanCurvature = sum / count;
            triangleResult.valid = std::isfinite(triangleResult.meanCurvature) &&
                                   finiteVector(triangleResult.normal);
            if (triangleResult.valid)
            {
                weightedCurvature += triangleResult.meanCurvature *
                                     triangleAreas[triangleIndex];
                validArea += triangleAreas[triangleIndex];
            }
        }

        if (!std::isfinite(weightedCurvature) ||
            !std::isfinite(validArea) || validArea <= 0.0)
        {
            cache = SGeometryCurvatureCache();
            return false;
        }

        cache.areaWeightedMeanCurvature = weightedCurvature / validArea;
        cache.valid = std::isfinite(cache.areaWeightedMeanCurvature);
        return cache.valid;
    }

    bool calculateParticleGeometryEquivalentRadius(
        double particleRadius,
        double geometryMeanCurvature,
        double& equivalentRadius)
    {
        equivalentRadius = 0.0;
        if (!std::isfinite(particleRadius) || particleRadius <= 0.0 ||
            !std::isfinite(geometryMeanCurvature))
        {
            return false;
        }

        const double particleCurvature = 1.0 / particleRadius;
        const double relativeCurvature =
            particleCurvature + geometryMeanCurvature;
        if (!std::isfinite(relativeCurvature) ||
            relativeCurvature <= particleCurvature *
                                 MIN_RELATIVE_CURVATURE_FACTOR)
        {
            return false;
        }

        equivalentRadius = 1.0 / relativeCurvature;
        return std::isfinite(equivalentRadius) && equivalentRadius > 0.0;
    }
}
