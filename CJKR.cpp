#include "CJKR.h"

#include "Helpers.h"

#include "ICustomPropertyManagerApi_1_0.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <sstream>
#include <vector>



using namespace std;
using namespace NApi;
using namespace NApiCore;
using namespace NApiCm;

namespace
{
    const double OVERLAP_EPS = 1.0e-12;
    const double VECTOR_EPS_SQUARED = 1.0e-30;
    const double TYPE_C_ROLLING_STIFFNESS_FACTOR = 2.0;
    const int JKR_ROOT_ITERATIONS = 100;
    const double CURVATURE_STATUS_PARTICLE_PARTICLE = 0.0;
    const double CURVATURE_STATUS_DEFAULT_FLAT = 1.0;
    const double CURVATURE_STATUS_EXPLICIT_FLAT = 2.0;
    const double CURVATURE_STATUS_EXPLICIT_CONVEX = 3.0;
    const double CURVATURE_STATUS_EXPLICIT_CONCAVE = 4.0;
    const double CURVATURE_STATUS_AUTOMATIC_FLAT = 5.0;
    const double CURVATURE_STATUS_AUTOMATIC_CONVEX = 6.0;
    const double CURVATURE_STATUS_AUTOMATIC_CONCAVE = 7.0;
    const double CURVATURE_STATUS_AUTOMATIC_UNAVAILABLE = 8.0;
    const double CURVATURE_STATUS_INVALID = 9.0;

    struct SCurvatureProfileDeclaration
    {
        SCurvatureProfileDeclaration()
            : hasFeatureEdges(false), separateFeatureEdges(true),
              hasFeatureAngle(false), featureAngleDegrees(80.0),
              lineNumber(0)
        {
        }

        bool hasFeatureEdges;
        bool separateFeatureEdges;
        bool hasFeatureAngle;
        double featureAngleDegrees;
        unsigned int lineNumber;
    };

    struct SPendingGeometryCurvature
    {
        SPendingGeometryCurvature()
            : automatic(false), firstPrincipalCurvature(0.0),
              secondPrincipalCurvature(0.0), lineNumber(0)
        {
        }

        string geometryName;
        bool automatic;
        string profileName;
        double firstPrincipalCurvature;
        double secondPrincipalCurvature;
        unsigned int lineNumber;
    };

    double clampNonNegative(double value)
    {
        return value > 0.0 ? value : 0.0;
    }

    double safeEquivalentRadius(double radiusA, double radiusB)
    {
        if (radiusA <= OVERLAP_EPS || radiusB <= OVERLAP_EPS)
        {
            return 0.0;
        }

        return radiusA * radiusB / (radiusA + radiusB);
    }

    bool isPositiveFinite(double value)
    {
        return std::isfinite(value) && value > 0.0;
    }

    bool isFiniteVector(const CSimple3DVector& value)
    {
        return std::isfinite(value.dx()) &&
               std::isfinite(value.dy()) &&
               std::isfinite(value.dz());
    }

    double effectivePropertyValue(NApiCore::ICustomPropertyDataApi_1_0* data,
                                  const char* name,
                                  unsigned int element)
    {
        if (data == 0 || !data->hasData(name))
        {
            return 0.0;
        }

        const double* value = data->getValue(name);
        double* delta = data->getDelta(name);
        return value != 0 && delta != 0 ? value[element] + delta[element] : 0.0;
    }

    void setPropertyValue(NApiCore::ICustomPropertyDataApi_1_0* data,
                          const char* name,
                          unsigned int element,
                          double target)
    {
        if (data == 0 || !data->hasData(name) || !std::isfinite(target))
        {
            return;
        }

        const double* value = data->getValue(name);
        double* delta = data->getDelta(name);
        if (value != 0 && delta != 0 && std::isfinite(value[element]))
        {
            // Assign rather than increment.  A non-finite accumulated delta
            // must not prevent a recoverable history value from being reset.
            delta[element] = target - value[element];
        }
    }

    void setVectorProperty(NApiCore::ICustomPropertyDataApi_1_0* data,
                           const char* name,
                           const CSimple3DVector& value)
    {
        setPropertyValue(data, name, 0, value.dx());
        setPropertyValue(data, name, 1, value.dy());
        setPropertyValue(data, name, 2, value.dz());
    }

    CSimple3DVector getVectorProperty(NApiCore::ICustomPropertyDataApi_1_0* data,
                                      const char* name)
    {
        return CSimple3DVector(effectivePropertyValue(data, name, 0),
                               effectivePropertyValue(data, name, 1),
                               effectivePropertyValue(data, name, 2));
    }

    double jkrSeparation(double patchRadius,
                         double equivalentRadius,
                         double equivalentYoungsModulus,
                         double surfaceEnergy)
    {
        return patchRadius * patchRadius / equivalentRadius
             - std::sqrt(4.0 * PI * surfaceEnergy * patchRadius /
                         equivalentYoungsModulus);
    }

    bool solveStableJkrPatchRadius(double physicalOverlap,
                                   double equivalentRadius,
                                   double equivalentYoungsModulus,
                                   double surfaceEnergy,
                                   double& patchRadius,
                                   double& criticalSeparation)
    {
        patchRadius = 0.0;
        criticalSeparation = 0.0;

        if (!std::isfinite(physicalOverlap) ||
            !isPositiveFinite(equivalentRadius) ||
            !isPositiveFinite(equivalentYoungsModulus) ||
            !isPositiveFinite(surfaceEnergy))
        {
            return false;
        }

        const double cutFactor = 0.75 - 1.0 / std::sqrt(2.0);
        const double cutoffPatch = std::cbrt(
            9.0 * PI * surfaceEnergy * equivalentRadius * equivalentRadius *
            cutFactor / (2.0 * equivalentYoungsModulus));
        criticalSeparation = jkrSeparation(cutoffPatch,
                                           equivalentRadius,
                                           equivalentYoungsModulus,
                                           surfaceEnergy);

        const double separationTolerance = std::max(
            1.0e-15,
            1.0e-12 * std::max(equivalentRadius, std::fabs(criticalSeparation)));
        if (!std::isfinite(criticalSeparation) ||
            physicalOverlap < criticalSeparation - separationTolerance)
        {
            return false;
        }

        // On the stable JKR branch separation(a) is monotonic above this point.
        double lower = std::cbrt(PI * surfaceEnergy * equivalentRadius *
                                 equivalentRadius /
                                 (4.0 * equivalentYoungsModulus));
        if (!isPositiveFinite(lower))
        {
            return false;
        }

        double upper = std::max(2.0 * lower,
            std::sqrt(equivalentRadius * clampNonNegative(physicalOverlap)) +
            2.0 * lower);
        int expansion = 0;
        while (expansion < 64 &&
               jkrSeparation(upper, equivalentRadius,
                             equivalentYoungsModulus, surfaceEnergy) < physicalOverlap)
        {
            upper *= 2.0;
            ++expansion;
        }

        if (!isPositiveFinite(upper) || expansion == 64)
        {
            return false;
        }

        for (int iteration = 0; iteration < JKR_ROOT_ITERATIONS; ++iteration)
        {
            const double middle = 0.5 * (lower + upper);
            const double calculatedSeparation = jkrSeparation(
                middle, equivalentRadius, equivalentYoungsModulus, surfaceEnergy);
            if (!std::isfinite(calculatedSeparation))
            {
                return false;
            }

            if (calculatedSeparation < physicalOverlap)
            {
                lower = middle;
            }
            else
            {
                upper = middle;
            }
        }

        patchRadius = 0.5 * (lower + upper);
        const double residual = std::fabs(jkrSeparation(
            patchRadius, equivalentRadius, equivalentYoungsModulus, surfaceEnergy) -
            physicalOverlap);
        const double residualTolerance = std::max(
            1.0e-14,
            1.0e-10 * std::max(equivalentRadius, std::fabs(physicalOverlap)));
        return isPositiveFinite(patchRadius) && residual <= residualTolerance;
    }

    bool parsePrincipalCurvature(const string& token, double& curvature)
    {
        curvature = 0.0;
        if (token == "inf" || token == "+inf" || token == "-inf" ||
            token == "flat")
        {
            return true;
        }

        errno = 0;
        char* end = 0;
        const double radius = std::strtod(token.c_str(), &end);
        if (end == token.c_str() || end == 0 || *end != '\0' ||
            errno == ERANGE || !std::isfinite(radius) || radius == 0.0)
        {
            return false;
        }

        curvature = 1.0 / radius;
        return std::isfinite(curvature);
    }

    bool parseFeatureAngle(const string& token, double& angleDegrees)
    {
        angleDegrees = 0.0;
        errno = 0;
        char* end = 0;
        const double value = std::strtod(token.c_str(), &end);
        if (end == token.c_str() || end == 0 || *end != '\0' ||
            errno == ERANGE || !std::isfinite(value) ||
            value <= 0.0 || value > 180.0)
        {
            return false;
        }
        angleDegrees = value;
        return true;
    }

    NJkrCurvature::CVector3 lookupAdd(
        const NJkrCurvature::CVector3& first,
        const NJkrCurvature::CVector3& second)
    {
        return NJkrCurvature::CVector3(
            first.x + second.x,
            first.y + second.y,
            first.z + second.z);
    }

    NJkrCurvature::CVector3 lookupSubtract(
        const NJkrCurvature::CVector3& first,
        const NJkrCurvature::CVector3& second)
    {
        return NJkrCurvature::CVector3(
            first.x - second.x,
            first.y - second.y,
            first.z - second.z);
    }

    NJkrCurvature::CVector3 lookupMultiply(
        const NJkrCurvature::CVector3& value,
        double scale)
    {
        return NJkrCurvature::CVector3(
            value.x * scale, value.y * scale, value.z * scale);
    }

    double lookupDot(const NJkrCurvature::CVector3& first,
                     const NJkrCurvature::CVector3& second)
    {
        return first.x * second.x +
               first.y * second.y +
               first.z * second.z;
    }

    NJkrCurvature::CVector3 lookupCross(
        const NJkrCurvature::CVector3& first,
        const NJkrCurvature::CVector3& second)
    {
        return NJkrCurvature::CVector3(
            first.y * second.z - first.z * second.y,
            first.z * second.x - first.x * second.z,
            first.x * second.y - first.y * second.x);
    }

    double lookupLengthSquared(const NJkrCurvature::CVector3& value)
    {
        return lookupDot(value, value);
    }

    bool normaliseLookupVector(NJkrCurvature::CVector3& value)
    {
        const double lengthSquared = lookupLengthSquared(value);
        if (!std::isfinite(lengthSquared) ||
            lengthSquared <= VECTOR_EPS_SQUARED)
        {
            return false;
        }
        value = lookupMultiply(value, 1.0 / std::sqrt(lengthSquared));
        return std::isfinite(value.x) &&
               std::isfinite(value.y) &&
               std::isfinite(value.z);
    }

    double pointSegmentDistanceSquared(
        const NJkrCurvature::CVector3& point,
        const NJkrCurvature::CVector3& first,
        const NJkrCurvature::CVector3& second)
    {
        const NJkrCurvature::CVector3 edge =
            lookupSubtract(second, first);
        const double edgeLengthSquared = lookupLengthSquared(edge);
        if (!std::isfinite(edgeLengthSquared) ||
            edgeLengthSquared <= VECTOR_EPS_SQUARED)
        {
            return lookupLengthSquared(lookupSubtract(point, first));
        }
        const double parameter = std::max(0.0, std::min(1.0,
            lookupDot(lookupSubtract(point, first), edge) /
            edgeLengthSquared));
        return lookupLengthSquared(lookupSubtract(
            point, lookupAdd(first, lookupMultiply(edge, parameter))));
    }

    double pointTriangleDistanceSquared(
        const NJkrCurvature::CVector3& point,
        const NJkrCurvature::CVector3& vertex0,
        const NJkrCurvature::CVector3& vertex1,
        const NJkrCurvature::CVector3& vertex2)
    {
        const NJkrCurvature::CVector3 edge01 =
            lookupSubtract(vertex1, vertex0);
        const NJkrCurvature::CVector3 edge02 =
            lookupSubtract(vertex2, vertex0);
        NJkrCurvature::CVector3 normal = lookupCross(edge01, edge02);
        const double normalLengthSquared = lookupLengthSquared(normal);
        if (!std::isfinite(normalLengthSquared) ||
            normalLengthSquared <= VECTOR_EPS_SQUARED)
        {
            return std::min(
                pointSegmentDistanceSquared(point, vertex0, vertex1),
                std::min(
                    pointSegmentDistanceSquared(point, vertex1, vertex2),
                    pointSegmentDistanceSquared(point, vertex2, vertex0)));
        }

        const double signedScale = lookupDot(
            lookupSubtract(point, vertex0), normal) / normalLengthSquared;
        const NJkrCurvature::CVector3 projected = lookupSubtract(
            point, lookupMultiply(normal, signedScale));
        const NJkrCurvature::CVector3 projectedOffset =
            lookupSubtract(projected, vertex0);
        const double dot00 = lookupDot(edge01, edge01);
        const double dot01 = lookupDot(edge01, edge02);
        const double dot11 = lookupDot(edge02, edge02);
        const double dot20 = lookupDot(projectedOffset, edge01);
        const double dot21 = lookupDot(projectedOffset, edge02);
        const double denominator = dot00 * dot11 - dot01 * dot01;
        if (std::isfinite(denominator) &&
            std::fabs(denominator) > VECTOR_EPS_SQUARED)
        {
            const double firstWeight =
                (dot11 * dot20 - dot01 * dot21) / denominator;
            const double secondWeight =
                (dot00 * dot21 - dot01 * dot20) / denominator;
            if (firstWeight >= -1.0e-10 &&
                secondWeight >= -1.0e-10 &&
                firstWeight + secondWeight <= 1.0 + 1.0e-10)
            {
                return lookupLengthSquared(lookupSubtract(point, projected));
            }
        }

        return std::min(
            pointSegmentDistanceSquared(point, vertex0, vertex1),
            std::min(
                pointSegmentDistanceSquared(point, vertex1, vertex2),
                pointSegmentDistanceSquared(point, vertex2, vertex0)));
    }

    bool buildGeometryCurvatureCache(
        NApiCore::IGeometryManagerApi_1_4* geometryManager,
        const char* geometryName,
        const NJkrCurvature::SCurvatureBuildOptions& options,
        NJkrCurvature::SGeometryCurvatureCache& cache,
        SJKRGeometryTriangleLookup& lookup)
    {
        lookup = SJKRGeometryTriangleLookup();
        if (geometryManager == 0 || geometryName == 0 ||
            geometryName[0] == '\0')
        {
            return false;
        }

        const double* meshBuffer = 0;
        if (!geometryManager->getGeometryMesh(
                geometryName, NApi::EPluginTransformSpace::LOCAL, meshBuffer) ||
            meshBuffer == 0)
        {
            return false;
        }
        const unsigned int meshBufferSize =
            geometryManager->getSizeMeshBuffer(geometryName);
        const unsigned int* triangleBuffer =
            geometryManager->getAllTriangleNodes(geometryName);
        const unsigned int triangleBufferSize =
            geometryManager->getSizeTriangleNodeBuffer(geometryName);
        if (meshBufferSize == 0 || meshBufferSize % 3 != 0 ||
            triangleBuffer == 0 || triangleBufferSize == 0 ||
            triangleBufferSize % 3 != 0)
        {
            return false;
        }

        std::vector<NJkrCurvature::CVector3> vertices;
        vertices.reserve(meshBufferSize / 3);
        for (unsigned int index = 0; index < meshBufferSize; index += 3)
        {
            vertices.push_back(NJkrCurvature::CVector3(
                meshBuffer[index], meshBuffer[index + 1],
                meshBuffer[index + 2]));
        }

        std::vector<NJkrCurvature::STriangle> triangles;
        triangles.reserve(triangleBufferSize / 3);
        for (unsigned int index = 0; index < triangleBufferSize; index += 3)
        {
            triangles.push_back(NJkrCurvature::STriangle(
                triangleBuffer[index], triangleBuffer[index + 1],
                triangleBuffer[index + 2]));
        }

        std::vector<NJkrCurvature::CVector3> globalVertices;
        const double* globalMeshBuffer = 0;
        if (geometryManager->getGeometryMesh(
                geometryName, NApi::EPluginTransformSpace::GLOBAL,
                globalMeshBuffer) &&
            globalMeshBuffer != 0 &&
            geometryManager->getSizeMeshBuffer(geometryName) ==
                meshBufferSize)
        {
            globalVertices.reserve(meshBufferSize / 3);
            for (unsigned int index = 0; index < meshBufferSize; index += 3)
            {
                globalVertices.push_back(NJkrCurvature::CVector3(
                    globalMeshBuffer[index], globalMeshBuffer[index + 1],
                    globalMeshBuffer[index + 2]));
            }
        }

        if (!NJkrCurvature::buildGeometryCurvatureCache(
                vertices, triangles, options, cache))
        {
            return false;
        }

        lookup.triangles.resize(triangles.size());
        NJkrCurvature::CVector3 minimum = vertices[0];
        NJkrCurvature::CVector3 maximum = vertices[0];
        for (std::size_t vertexIndex = 1;
             vertexIndex < vertices.size(); ++vertexIndex)
        {
            minimum.x = std::min(minimum.x, vertices[vertexIndex].x);
            minimum.y = std::min(minimum.y, vertices[vertexIndex].y);
            minimum.z = std::min(minimum.z, vertices[vertexIndex].z);
            maximum.x = std::max(maximum.x, vertices[vertexIndex].x);
            maximum.y = std::max(maximum.y, vertices[vertexIndex].y);
            maximum.z = std::max(maximum.z, vertices[vertexIndex].z);
        }
        lookup.lengthScale = std::sqrt(lookupLengthSquared(
            lookupSubtract(maximum, minimum)));
        if (!std::isfinite(lookup.lengthScale) ||
            lookup.lengthScale <= 0.0)
        {
            lookup.lengthScale = 1.0;
        }

        for (std::size_t triangleIndex = 0;
             triangleIndex < triangles.size(); ++triangleIndex)
        {
            const NJkrCurvature::STriangle& triangle =
                triangles[triangleIndex];
            if (triangle.vertex0 >= vertices.size() ||
                triangle.vertex1 >= vertices.size() ||
                triangle.vertex2 >= vertices.size())
            {
                continue;
            }
            SJKRTriangleLookup& triangleLookup =
                lookup.triangles[triangleIndex];
            triangleLookup.localVertices[0] = vertices[triangle.vertex0];
            triangleLookup.localVertices[1] = vertices[triangle.vertex1];
            triangleLookup.localVertices[2] = vertices[triangle.vertex2];
            triangleLookup.localCentroid = lookupMultiply(lookupAdd(
                lookupAdd(triangleLookup.localVertices[0],
                          triangleLookup.localVertices[1]),
                triangleLookup.localVertices[2]), 1.0 / 3.0);
            const NJkrCurvature::CVector3 twiceAreaNormal = lookupCross(
                lookupSubtract(triangleLookup.localVertices[1],
                               triangleLookup.localVertices[0]),
                lookupSubtract(triangleLookup.localVertices[2],
                               triangleLookup.localVertices[0]));
            const double twiceArea = std::sqrt(
                lookupLengthSquared(twiceAreaNormal));
            if (std::isfinite(twiceArea) && twiceArea > 0.0)
            {
                triangleLookup.area = 0.5 * twiceArea;
                triangleLookup.localNormal = lookupMultiply(
                    twiceAreaNormal, 1.0 / twiceArea);
            }

            if (globalVertices.size() == vertices.size())
            {
                triangleLookup.initialGlobalCentroid = lookupMultiply(
                    lookupAdd(lookupAdd(
                        globalVertices[triangle.vertex0],
                        globalVertices[triangle.vertex1]),
                        globalVertices[triangle.vertex2]), 1.0 / 3.0);
                triangleLookup.hasInitialGlobalCentroid = true;
            }
        }
        return true;
    }
}

SJKRTriangleLookup::SJKRTriangleLookup()
    : localVertices(), localCentroid(), initialGlobalCentroid(),
      localNormal(), area(0.0), hasInitialGlobalCentroid(false)
{
}

SJKRGeometryTriangleLookup::SJKRGeometryTriangleLookup()
    : triangles(), lengthScale(1.0)
{
}

bool CHertzMindlin::resolveGeometryTriangle(
    const char* geometryName,
    int globalTriangleId,
    double triangleArea,
    double trianglePositionX,
    double trianglePositionY,
    double trianglePositionZ,
    double contactPointX,
    double contactPointY,
    double contactPointZ,
    double geometryNormalX,
    double geometryNormalY,
    double geometryNormalZ,
    const double orientation[9],
    std::size_t& localTriangleId)
{
    localTriangleId = 0;
    if (geometryName == 0 || geometryName[0] == '\0' ||
        globalTriangleId < 0 || orientation == 0 ||
        !std::isfinite(triangleArea) || triangleArea <= 0.0)
    {
        return false;
    }

    const double finiteInputs[] = {
        trianglePositionX, trianglePositionY, trianglePositionZ,
        contactPointX, contactPointY, contactPointZ,
        geometryNormalX, geometryNormalY, geometryNormalZ
    };
    for (unsigned int index = 0;
         index < sizeof(finiteInputs) / sizeof(finiteInputs[0]); ++index)
    {
        if (!std::isfinite(finiteInputs[index]))
        {
            return false;
        }
    }
    for (unsigned int index = 0; index < 9; ++index)
    {
        if (!std::isfinite(orientation[index]))
        {
            return false;
        }
    }

    std::lock_guard<std::mutex> mappingLock(
        m_geometryTriangleMappingMutex);
    const std::map<std::string,
        NJkrCurvature::SGeometryCurvatureCache>::const_iterator curvature =
        m_geometryCurvatureCaches.find(geometryName);
    const std::map<std::string,
        SJKRGeometryTriangleLookup>::const_iterator geometryLookup =
        m_geometryTriangleLookups.find(geometryName);
    if (curvature == m_geometryCurvatureCaches.end() ||
        geometryLookup == m_geometryTriangleLookups.end() ||
        geometryLookup->second.triangles.size() !=
            curvature->second.triangles.size() ||
        geometryLookup->second.triangles.empty())
    {
        return false;
    }

    std::map<int, std::size_t>& knownIds =
        m_geometryTriangleIdMappings[geometryName];
    const std::map<int, std::size_t>::const_iterator known =
        knownIds.find(globalTriangleId);
    if (known != knownIds.end())
    {
        if (known->second < curvature->second.triangles.size())
        {
            localTriangleId = known->second;
            return true;
        }
        knownIds.erase(globalTriangleId);
    }

    const SJKRGeometryTriangleLookup& lookup = geometryLookup->second;
    const NJkrCurvature::CVector3 trianglePosition(
        trianglePositionX, trianglePositionY, trianglePositionZ);
    const double areaTolerance = std::max(
        1.0e-18, triangleArea * 1.0e-5);
    const double positionMagnitude = std::max(1.0,
        std::max(std::fabs(trianglePositionX),
        std::max(std::fabs(trianglePositionY),
                 std::fabs(trianglePositionZ))));
    const double centroidTolerance = std::max(
        lookup.lengthScale * 1.0e-8,
        128.0 * std::numeric_limits<double>::epsilon() *
            positionMagnitude);
    const double centroidToleranceSquared =
        centroidTolerance * centroidTolerance;
    double nearestCentroidDistance =
        std::numeric_limits<double>::infinity();
    std::size_t nearestCentroidTriangle = 0;
    for (std::size_t triangleIndex = 0;
         triangleIndex < lookup.triangles.size(); ++triangleIndex)
    {
        const SJKRTriangleLookup& candidate =
            lookup.triangles[triangleIndex];
        if (!candidate.hasInitialGlobalCentroid ||
            candidate.area <= 0.0 ||
            std::fabs(candidate.area - triangleArea) > areaTolerance)
        {
            continue;
        }
        const double distanceSquared = lookupLengthSquared(lookupSubtract(
            trianglePosition, candidate.initialGlobalCentroid));
        if (distanceSquared < nearestCentroidDistance)
        {
            nearestCentroidDistance = distanceSquared;
            nearestCentroidTriangle = triangleIndex;
        }
    }
    if (nearestCentroidDistance <= centroidToleranceSquared)
    {
        knownIds[globalTriangleId] = nearestCentroidTriangle;
        localTriangleId = nearestCentroidTriangle;
        return true;
    }

    const NJkrCurvature::CVector3 globalRelativeContact(
        contactPointX - trianglePositionX,
        contactPointY - trianglePositionY,
        contactPointZ - trianglePositionZ);
    const NJkrCurvature::CVector3 localRelativeContact(
        orientation[0] * globalRelativeContact.x +
            orientation[3] * globalRelativeContact.y +
            orientation[6] * globalRelativeContact.z,
        orientation[1] * globalRelativeContact.x +
            orientation[4] * globalRelativeContact.y +
            orientation[7] * globalRelativeContact.z,
        orientation[2] * globalRelativeContact.x +
            orientation[5] * globalRelativeContact.y +
            orientation[8] * globalRelativeContact.z);
    NJkrCurvature::CVector3 localGeometryNormal(
        orientation[0] * geometryNormalX +
            orientation[3] * geometryNormalY +
            orientation[6] * geometryNormalZ,
        orientation[1] * geometryNormalX +
            orientation[4] * geometryNormalY +
            orientation[7] * geometryNormalZ,
        orientation[2] * geometryNormalX +
            orientation[5] * geometryNormalY +
            orientation[8] * geometryNormalZ);
    if (!normaliseLookupVector(localGeometryNormal))
    {
        return false;
    }

    double bestScore = std::numeric_limits<double>::infinity();
    std::size_t bestTriangle = 0;
    bool foundTriangle = false;
    for (std::size_t triangleIndex = 0;
         triangleIndex < lookup.triangles.size(); ++triangleIndex)
    {
        const SJKRTriangleLookup& candidate =
            lookup.triangles[triangleIndex];
        if (candidate.area <= 0.0 ||
            std::fabs(candidate.area - triangleArea) > areaTolerance)
        {
            continue;
        }
        const double normalAlignment = std::fabs(lookupDot(
            candidate.localNormal, localGeometryNormal));
        if (!std::isfinite(normalAlignment) || normalAlignment < 0.90)
        {
            continue;
        }
        const NJkrCurvature::CVector3 centered0 = lookupSubtract(
            candidate.localVertices[0], candidate.localCentroid);
        const NJkrCurvature::CVector3 centered1 = lookupSubtract(
            candidate.localVertices[1], candidate.localCentroid);
        const NJkrCurvature::CVector3 centered2 = lookupSubtract(
            candidate.localVertices[2], candidate.localCentroid);
        const double distanceSquared = pointTriangleDistanceSquared(
            localRelativeContact, centered0, centered1, centered2);
        const double triangleLengthScale = std::sqrt(
            std::max(candidate.area, 1.0e-30));
        const double distanceTolerance = std::max(
            lookup.lengthScale * 1.0e-10,
            triangleLengthScale * 1.0e-5);
        if (!std::isfinite(distanceSquared) ||
            distanceSquared > distanceTolerance * distanceTolerance)
        {
            continue;
        }
        const double relativeAreaError =
            std::fabs(candidate.area - triangleArea) / triangleArea;
        const double score =
            distanceSquared /
                std::max(candidate.area, 1.0e-30) +
            (1.0 - normalAlignment) * (1.0 - normalAlignment) +
            relativeAreaError * relativeAreaError;
        if (score < bestScore)
        {
            bestScore = score;
            bestTriangle = triangleIndex;
            foundTriangle = true;
        }
    }
    if (!foundTriangle)
    {
        return false;
    }

    knownIds[globalTriangleId] = bestTriangle;
    localTriangleId = bestTriangle;
    return true;
}

const string CHertzMindlin::PREFS_FILE = "jkr_prefs.txt";
const string CHertzMindlin::Adhesion_PROPERTY = "Adhesion";
const string CHertzMindlin::Friction_PROPERTY = "Friction";
const string CHertzMindlin::CONTACT_STATE_PROPERTY = "JKR Contact State";
const string CHertzMindlin::ROLLING_DISPLACEMENT_PROPERTY = "JKR Rolling Displacement";
const string CHertzMindlin::ACTUAL_TANGENTIAL_FORCE_PROPERTY = "JKR Actual Tangential Force";
const string CHertzMindlin::TANGENTIAL_FORCE_LIMIT_PROPERTY = "JKR Tangential Force Limit";
const string CHertzMindlin::REPULSIVE_NORMAL_FORCE_PROPERTY = "JKR Repulsive Normal Force";
const string CHertzMindlin::ADHESIVE_NORMAL_FORCE_PROPERTY = "JKR Adhesive Normal Force";
const string CHertzMindlin::NET_NORMAL_FORCE_PROPERTY = "JKR Net Normal Force";
const string CHertzMindlin::CONTACT_PATCH_RADIUS_PROPERTY = "JKR Contact Patch Radius";
const string CHertzMindlin::CONTACT_SLIP_SPEED_PROPERTY = "JKR Contact Slip Speed";
const string CHertzMindlin::ROLLING_TORQUE_PROPERTY = "JKR Rolling Torque";
const string CHertzMindlin::ROLLING_TORQUE_LIMIT_PROPERTY = "JKR Rolling Torque Limit";
const string CHertzMindlin::EFFECTIVE_RADIUS_PROPERTY = "JKR Effective Radius";
const string CHertzMindlin::GEOMETRY_CURVATURE_PROPERTY = "JKR Geometry Mean Curvature";
const string CHertzMindlin::FIRST_PRINCIPAL_CURVATURE_PROPERTY = "JKR Max Principal Curvature";
const string CHertzMindlin::SECOND_PRINCIPAL_CURVATURE_PROPERTY = "JKR Min Principal Curvature";
const string CHertzMindlin::CURVATURE_CONFIDENCE_PROPERTY = "JKR Curvature Confidence";
const string CHertzMindlin::CURVATURE_STATUS_PROPERTY = "JKR Curvature Status";
const string CHertzMindlin::THEORETICAL_PULL_OFF_PROPERTY = "JKR Theoretical Pull-off Force";

CHertzMindlin::CHertzMindlin() :
    m_cohesiveItems(),
    m_geometryCurvatures(),
    m_defaultCurvatureOptions(),
    m_geometryCurvatureCaches(),
    m_geometryTriangleLookups(),
    m_geometryTriangleIdMappings(),
    m_geometryTriangleMappingMutex(),
    m_geomMgr(0),
    m_geometryPropertyManager(0),
    m_adhesionPropertyIndex(NApi::NO_ID),
    m_frictionPropertyIndex(NApi::NO_ID)

{
    ;
}

CHertzMindlin::~CHertzMindlin()
{
    ;
}

void CHertzMindlin::getPreferenceFileName(char prefFileName[FILE_PATH_MAX_LENGTH])
{
    // Copy in pref file name
    strcpy(prefFileName, PREFS_FILE.c_str());
}

bool CHertzMindlin::isThreadSafe()
{
    // thread safe
    return true;
}

bool CHertzMindlin::setup(NApiCore::IApiManager_1_0& apiManager,
                       const char                 prefFile[],
                       char                       customMsg[NApi::ERROR_MSG_MAX_LENGTH])
{
    (void)apiManager;
    customMsg[0] = '\0';

    if (prefFile == 0 || prefFile[0] == '\0')
    {
        std::strncpy(customMsg, "JKR preference file path is empty.",
                     NApi::ERROR_MSG_MAX_LENGTH - 1);
        customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
        return false;
    }

    ifstream prefsFile(prefFile);
    if (!prefsFile)
    {
        std::strncpy(customMsg, "Unable to open the JKR preference file.",
                     NApi::ERROR_MSG_MAX_LENGTH - 1);
        customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
        return false;
    }

    m_cohesiveItems.clear();
    m_geometryCurvatures.clear();
    m_defaultCurvatureOptions = NJkrCurvature::SCurvatureBuildOptions();
    map<string, SCurvatureProfileDeclaration> profileDeclarations;
    vector<SPendingGeometryCurvature> pendingGeometryCurvatures;
    string line;
    unsigned int lineNumber = 0;
    while (std::getline(prefsFile, line))
    {
        ++lineNumber;
        const string::size_type comment = line.find('#');
        if (comment != string::npos)
        {
            line.erase(comment);
        }

        istringstream parser(line);
        string pairName;
        double surfaceEnergy = 0.0;
        if (!(parser >> pairName))
        {
            continue;
        }

        if (pairName == "curvature_profile")
        {
            string profileName;
            SCurvatureProfileDeclaration declaration;
            declaration.lineNumber = lineNumber;
            bool validProfile = static_cast<bool>(parser >> profileName) &&
                                !profileName.empty();
            bool hasSetting = false;
            string settingName;
            while (validProfile && parser >> settingName)
            {
                hasSetting = true;
                string settingValue;
                if (!(parser >> settingValue))
                {
                    validProfile = false;
                    break;
                }

                if (settingName == "feature_edges" &&
                    !declaration.hasFeatureEdges)
                {
                    declaration.hasFeatureEdges = true;
                    if (settingValue == "on")
                    {
                        declaration.separateFeatureEdges = true;
                    }
                    else if (settingValue == "off")
                    {
                        declaration.separateFeatureEdges = false;
                    }
                    else
                    {
                        validProfile = false;
                    }
                }
                else if (settingName == "feature_angle_deg" &&
                         !declaration.hasFeatureAngle)
                {
                    declaration.hasFeatureAngle = true;
                    validProfile = parseFeatureAngle(
                        settingValue, declaration.featureAngleDegrees);
                }
                else
                {
                    validProfile = false;
                }
            }

            if (!validProfile || !hasSetting ||
                profileDeclarations.find(profileName) !=
                    profileDeclarations.end())
            {
                ostringstream error;
                error << "Invalid or duplicate curvature profile at line "
                      << lineNumber << ". Expected curvature_profile name "
                         "feature_edges on|off and/or feature_angle_deg "
                         "valueInRange(0,180].";
                const string message = error.str();
                std::strncpy(customMsg, message.c_str(),
                             NApi::ERROR_MSG_MAX_LENGTH - 1);
                customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
                return false;
            }
            profileDeclarations.insert(std::make_pair(
                profileName, declaration));
            continue;
        }

        if (pairName == "geometry_curvature")
        {
            string geometryName;
            string firstRadiusToken;
            string secondRadiusToken;
            string trailingToken;
            if (!(parser >> geometryName >> firstRadiusToken))
            {
                ostringstream error;
                error << "Invalid geometry curvature at line " << lineNumber
                      << ". Expected geometry_curvature geometryName auto, "
                         "flat, or signedRadius1 signedRadius2.";
                const string message = error.str();
                std::strncpy(customMsg, message.c_str(),
                             NApi::ERROR_MSG_MAX_LENGTH - 1);
                customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
                return false;
            }

            bool validDefinition = true;
            SPendingGeometryCurvature pending;
            pending.geometryName = geometryName;
            pending.lineNumber = lineNumber;
            if (firstRadiusToken == "auto")
            {
                pending.automatic = true;
                pending.profileName = "default";
                string profileKeyword;
                if (parser >> profileKeyword)
                {
                    validDefinition = profileKeyword == "profile" &&
                        static_cast<bool>(parser >> pending.profileName) &&
                        !(parser >> trailingToken);
                }
            }
            else if (firstRadiusToken == "flat")
            {
                pending.automatic = false;
                pending.firstPrincipalCurvature = 0.0;
                pending.secondPrincipalCurvature = 0.0;
                validDefinition = !(parser >> trailingToken);
            }
            else if (parser >> secondRadiusToken)
            {
                pending.automatic = false;
                validDefinition = !(parser >> trailingToken) &&
                    parsePrincipalCurvature(
                        firstRadiusToken,
                        pending.firstPrincipalCurvature) &&
                    parsePrincipalCurvature(
                        secondRadiusToken,
                        pending.secondPrincipalCurvature);
            }
            else
            {
                validDefinition = false;
            }

            if (!validDefinition || pending.geometryName.empty() ||
                (pending.automatic && pending.profileName.empty()))
            {
                ostringstream error;
                error << "Invalid geometry curvature at line "
                      << lineNumber << ". Expected geometry_curvature "
                         "geometryName auto [profile profileName], flat, "
                         "or non-zero signed radii.";
                const string message = error.str();
                std::strncpy(customMsg, message.c_str(),
                             NApi::ERROR_MSG_MAX_LENGTH - 1);
                customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
                return false;
            }
            pendingGeometryCurvatures.push_back(pending);
            continue;
        }

        string trailingToken;
        const string::size_type separator = pairName.find(':');
        if (!(parser >> surfaceEnergy) || separator == string::npos ||
            separator == 0 || separator + 1 >= pairName.size() ||
            pairName.find(':', separator + 1) != string::npos ||
            (parser >> trailingToken) ||
            !std::isfinite(surfaceEnergy) || surfaceEnergy < 0.0)
        {
            ostringstream error;
            error << "Invalid JKR preference at line " << lineNumber
                  << ". Expected materialA:materialB nonNegativeSurfaceEnergy.";
            const string message = error.str();
            std::strncpy(customMsg, message.c_str(),
                         NApi::ERROR_MSG_MAX_LENGTH - 1);
            customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
            return false;
        }

        m_cohesiveItems.addCohesion(pairName.substr(0, separator),
                                    pairName.substr(separator + 1),
                                    surfaceEnergy);
    }

    map<string, NJkrCurvature::SCurvatureBuildOptions> resolvedProfiles;
    const map<string, SCurvatureProfileDeclaration>::const_iterator
        defaultDeclaration = profileDeclarations.find("default");
    if (defaultDeclaration != profileDeclarations.end())
    {
        if (defaultDeclaration->second.hasFeatureEdges)
        {
            m_defaultCurvatureOptions.separateFeatureEdges =
                defaultDeclaration->second.separateFeatureEdges;
        }
        if (defaultDeclaration->second.hasFeatureAngle)
        {
            m_defaultCurvatureOptions.featureAngleDegrees =
                defaultDeclaration->second.featureAngleDegrees;
        }
    }
    resolvedProfiles.insert(std::make_pair(
        string("default"), m_defaultCurvatureOptions));

    for (map<string, SCurvatureProfileDeclaration>::const_iterator profile =
             profileDeclarations.begin();
         profile != profileDeclarations.end(); ++profile)
    {
        if (profile->first == "default")
        {
            continue;
        }
        NJkrCurvature::SCurvatureBuildOptions options =
            m_defaultCurvatureOptions;
        if (profile->second.hasFeatureEdges)
        {
            options.separateFeatureEdges =
                profile->second.separateFeatureEdges;
        }
        if (profile->second.hasFeatureAngle)
        {
            options.featureAngleDegrees =
                profile->second.featureAngleDegrees;
        }
        resolvedProfiles.insert(std::make_pair(profile->first, options));
    }

    for (vector<SPendingGeometryCurvature>::const_iterator pending =
             pendingGeometryCurvatures.begin();
         pending != pendingGeometryCurvatures.end(); ++pending)
    {
        bool added = false;
        if (pending->automatic)
        {
            const map<string,
                NJkrCurvature::SCurvatureBuildOptions>::const_iterator profile =
                resolvedProfiles.find(pending->profileName);
            if (profile == resolvedProfiles.end())
            {
                ostringstream error;
                error << "Unknown curvature profile '" << pending->profileName
                      << "' at line " << pending->lineNumber << ".";
                const string message = error.str();
                std::strncpy(customMsg, message.c_str(),
                             NApi::ERROR_MSG_MAX_LENGTH - 1);
                customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
                return false;
            }
            added = m_geometryCurvatures.addAutomatic(
                pending->geometryName, profile->second);
        }
        else
        {
            added = m_geometryCurvatures.addExplicit(
                pending->geometryName,
                pending->firstPrincipalCurvature,
                pending->secondPrincipalCurvature);
        }
        if (!added)
        {
            ostringstream error;
            error << "Duplicate or invalid geometry curvature at line "
                  << pending->lineNumber << ".";
            const string message = error.str();
            std::strncpy(customMsg, message.c_str(),
                         NApi::ERROR_MSG_MAX_LENGTH - 1);
            customMsg[NApi::ERROR_MSG_MAX_LENGTH - 1] = '\0';
            return false;
        }
    }

    return true;
}

bool CHertzMindlin::usesCustomProperties()
{
    // Use custom properties
    return true;
}

unsigned int CHertzMindlin::getNumberOfRequiredProperties(
    const NApi::EPluginPropertyCategory category)
{
    if (category == eGeometry)
    {
        return 2;
    }
    else if (category == eContact)
    {
        return 18;
    }
    else
    {
        return 0;
    }
}

bool CHertzMindlin::getDetailsForProperty(
    unsigned int				propertyIndex,
    EPluginPropertyCategory     category,
    char                        name[CUSTOM_PROP_MAX_NAME_LENGTH],
    EPluginPropertyDataTypes& dataType,
    unsigned int& numberOfElements,
    EPluginPropertyUnitTypes& unitType,
    char                            initValBuff[NApi::BUFF_SIZE])

{
    const char* defVal = "0";

    // Geometry totals are retained for existing EDEM decks and Analyst plots.
    if (propertyIndex == 0 && eGeometry == category)
    {
        strcpy(name, Adhesion_PROPERTY.c_str());
        dataType = eDouble;
        numberOfElements = 1;
        unitType = eForce;
        strcpy(initValBuff, defVal);
        return true;
    }
    else if (propertyIndex == 1 && eGeometry == category)
    {
        strcpy(name, Friction_PROPERTY.c_str());
        dataType = eDouble;
        numberOfElements = 1;
        unitType = eForce;
        strcpy(initValBuff, defVal);
        return true;
    }

    if (eContact == category)
    {
        const string* propertyName = 0;
        switch (propertyIndex)
        {
            case 0:
                propertyName = &CONTACT_STATE_PROPERTY;
                unitType = eNone;
                break;
            case 1:
                propertyName = &ROLLING_DISPLACEMENT_PROPERTY;
                unitType = eLength;
                numberOfElements = 3;
                break;
            case 2:
                propertyName = &ACTUAL_TANGENTIAL_FORCE_PROPERTY;
                unitType = eForce;
                break;
            case 3:
                propertyName = &TANGENTIAL_FORCE_LIMIT_PROPERTY;
                unitType = eForce;
                break;
            case 4:
                propertyName = &REPULSIVE_NORMAL_FORCE_PROPERTY;
                unitType = eForce;
                break;
            case 5:
                propertyName = &ADHESIVE_NORMAL_FORCE_PROPERTY;
                unitType = eForce;
                break;
            case 6:
                propertyName = &NET_NORMAL_FORCE_PROPERTY;
                unitType = eForce;
                break;
            case 7:
                propertyName = &CONTACT_PATCH_RADIUS_PROPERTY;
                unitType = eLength;
                break;
            case 8:
                propertyName = &CONTACT_SLIP_SPEED_PROPERTY;
                unitType = eVelocity;
                break;
            case 9:
                propertyName = &ROLLING_TORQUE_PROPERTY;
                unitType = eTorque;
                break;
            case 10:
                propertyName = &ROLLING_TORQUE_LIMIT_PROPERTY;
                unitType = eTorque;
                break;
            case 11:
                propertyName = &EFFECTIVE_RADIUS_PROPERTY;
                unitType = eLength;
                break;
            case 12:
                propertyName = &GEOMETRY_CURVATURE_PROPERTY;
                // EDEM API V2.3 has no inverse-length custom property unit.
                unitType = eNone;
                break;
            case 13:
                propertyName = &FIRST_PRINCIPAL_CURVATURE_PROPERTY;
                // EDEM API V2.3 has no inverse-length custom property unit.
                unitType = eNone;
                break;
            case 14:
                propertyName = &SECOND_PRINCIPAL_CURVATURE_PROPERTY;
                unitType = eNone;
                break;
            case 15:
                propertyName = &CURVATURE_CONFIDENCE_PROPERTY;
                unitType = eNone;
                break;
            case 16:
                propertyName = &CURVATURE_STATUS_PROPERTY;
                unitType = eNone;
                break;
            case 17:
                propertyName = &THEORETICAL_PULL_OFF_PROPERTY;
                unitType = eForce;
                break;
            default:
                return false;
        }

        strcpy(name, propertyName->c_str());
        dataType = eDouble;
        if (propertyIndex != 1)
        {
            numberOfElements = 1;
        }
        strcpy(initValBuff, propertyIndex == 1 ? "0,0,0" : defVal);
        return true;
    }


    return false;
}


bool CHertzMindlin::starting(NApiCore::IApiManager_1_0& apiManager, int numThreads)
{
    (void)numThreads;
    m_geometryCurvatureCaches.clear();
    m_geometryTriangleLookups.clear();
    m_geometryTriangleIdMappings.clear();
    m_adhesionPropertyIndex = NApi::NO_ID;
    m_frictionPropertyIndex = NApi::NO_ID;

    m_geomMgr = static_cast<NApiCore::IGeometryManagerApi_1_4*>(
        apiManager.getApi(eGeometryManager, 1, 4));
    m_geometryPropertyManager =
        static_cast<NApiCore::ICustomPropertyManagerApi_1_0*>(
            apiManager.getApi(eGeometryCustomPropertyManager, 1, 0));

    if (0 == m_geomMgr || 0 == m_geometryPropertyManager)
    {
        if (m_geometryPropertyManager != 0)
        {
            apiManager.release(m_geometryPropertyManager);
            m_geometryPropertyManager = 0;
        }
        if (m_geomMgr != 0)
        {
            apiManager.release(m_geomMgr);
            m_geomMgr = 0;
        }
        return false;
    }

    m_adhesionPropertyIndex = m_geometryPropertyManager->getPropertyIndex(
        Adhesion_PROPERTY.c_str());
    m_frictionPropertyIndex = m_geometryPropertyManager->getPropertyIndex(
        Friction_PROPERTY.c_str());

    const int nameBufferSize = m_geomMgr->getAllGeometryNamesSize();
    if (nameBufferSize > 0)
    {
        std::vector<char> names(static_cast<std::size_t>(nameBufferSize), '\0');
        const int geometryCount = m_geomMgr->getAllGeometryNames(&names[0]);
        std::size_t namePosition = 0;
        for (int geometryIndex = 0;
             geometryIndex < geometryCount && namePosition < names.size();
             ++geometryIndex)
        {
            const char* geometryName = &names[namePosition];
            const std::size_t remaining = names.size() - namePosition;
            const std::size_t nameLength = std::strlen(geometryName);
            if (nameLength == 0 || nameLength >= remaining)
            {
                break;
            }

            NJkrCurvature::SGeometryCurvatureCache cache;
            SJKRGeometryTriangleLookup triangleLookup;
            CGeometryCurvatureList::SDefinition definition;
            NJkrCurvature::SCurvatureBuildOptions curvatureOptions =
                m_defaultCurvatureOptions;
            if (m_geometryCurvatures.getDefinition(
                    geometryName, definition) &&
                definition.mode == CGeometryCurvatureList::eAutomatic)
            {
                curvatureOptions = definition.automaticOptions;
            }
            if (buildGeometryCurvatureCache(
                    m_geomMgr, geometryName, curvatureOptions, cache,
                    triangleLookup))
            {
                m_geometryCurvatureCaches.insert(std::make_pair(
                    string(geometryName), cache));
                m_geometryTriangleLookups.insert(std::make_pair(
                    string(geometryName), triangleLookup));
            }
            namePosition += nameLength + 1;
        }
    }
    m_geomMgr->resetTransferredData();

    return true;
}

void CHertzMindlin::stopping(NApiCore::IApiManager_1_0& apiManager)
{
    m_geometryCurvatureCaches.clear();
    m_geometryTriangleLookups.clear();
    m_geometryTriangleIdMappings.clear();
    m_adhesionPropertyIndex = NApi::NO_ID;
    m_frictionPropertyIndex = NApi::NO_ID;
    if (m_geometryPropertyManager != 0)
    {
        apiManager.release(m_geometryPropertyManager);
        m_geometryPropertyManager = 0;
    }
    if (m_geomMgr != 0)
    {
        apiManager.release(m_geomMgr);
        m_geomMgr = 0;
    }
}

void CHertzMindlin::configForTimeStep(NApiCore::ICustomPropertyDataApi_1_0* simPropData,
    NApiCore::ICustomPropertyDataApi_1_0* particlePropData)

{
    (void)simPropData;
    (void)particlePropData;

    // Property indices are deck-local, so they are resolved by name in
    // starting() and applied to every configured geometry here.
    if (m_geomMgr != 0)
    {
        if (m_adhesionPropertyIndex != NApi::NO_ID)
        {
            m_geomMgr->resetCustomPropertyForAllGeometries(
                m_adhesionPropertyIndex, 0.0);
        }
        if (m_frictionPropertyIndex != NApi::NO_ID)
        {
            m_geomMgr->resetCustomPropertyForAllGeometries(
                m_frictionPropertyIndex, 0.0);
        }
    }

}



NApi::ECalculateResult CHertzMindlin::calculateForce(
    int          threadId,
    double       time,
    double       timestep,
    int          elem1Id,
    const char   elem1Type[],
    double       elem1Mass,
    double       elem1Density,
    double       elem1Volume,
    unsigned int elem1Surfaces,
    double       elem1MoIX,
    double       elem1MoIY,
    double       elem1MoIZ,
    double       elem1ShearMod,
    double       elem1Poisson,
    double       elem1ContactRadius,
    double       elem1PhysicalRadius,
    double       elem1PosX,
    double       elem1PosY,
    double       elem1PosZ,
    double       elem1ComX,
    double       elem1ComY,
    double       elem1ComZ,
    double       elem1ContactPointVelX,
    double       elem1ContactPointVelY,
    double       elem1ContactPointVelZ,
    double       elem1VelX,
    double       elem1VelY,
    double       elem1VelZ,
    double       elem1AngVelX,
    double       elem1AngVelY,
    double       elem1AngVelZ,
    double       elem1Charge,
    double       elem1WorkFunction,
    const double elem1Orientation[9],
    NApiCore::ICustomPropertyDataApi_1_0* elem1PropData,
    bool         elem2IsSurf,
    int          elem2Id,
    const char   elem2Type[],
    double       elem2Mass,
    double       elem2Density,
    double       elem2Volume,
    unsigned int elem2Surfaces,
    double       elem2MoIX,
    double       elem2MoIY,
    double       elem2MoIZ,
    double       elem2Area,
    double       elem2ShearMod,
    double       elem2Poisson,
    double       elem2ContactRadius,
    double       elem2PhysicalRadius,
    double       elem2PosX,
    double       elem2PosY,
    double       elem2PosZ,
    double       elem2ComX,
    double       elem2ComY,
    double       elem2ComZ,
    double       elem2ContactPointVelX,
    double       elem2ContactPointVelY,
    double       elem2ContactPointVelZ,
    double       elem2VelX,
    double       elem2VelY,
    double       elem2VelZ,
    double       elem2AngVelX,
    double       elem2AngVelY,
    double       elem2AngVelZ,
    double       elem2Charge,
    double       elem2WorkFunction,
    const double elem2Orientation[9],
    NApiCore::ICustomPropertyDataApi_1_0* elem2PropData,
    NApiCore::ICustomPropertyDataApi_1_0* contactPropData,
    NApiCore::ICustomPropertyDataApi_1_0* simulationPropData,
    double       coeffRest,
    double       staticFriction,
    double       rollingFriction,
    double       contactPointX,
    double       contactPointY,
    double       contactPointZ,
    double       normalContactOverlap,
    double       normalPhysicalOverlap,
    double& tangentialPhysicalOverlapX,
    double& tangentialPhysicalOverlapY,
    double& tangentialPhysicalOverlapZ,
    double& calculatedNormalForceX,
    double& calculatedNormalForceY,
    double& calculatedNormalForceZ,
    double& calculatedUnsymNormalForceX,
    double& calculatedUnsymNormalForceY,
    double& calculatedUnsymNormalForceZ,
    double& calculatedTangentialForceX,
    double& calculatedTangentialForceY,
    double& calculatedTangentialForceZ,
    double& calculatedUnsymTangentialForceX,
    double& calculatedUnsymTangentialForceY,
    double& calculatedUnsymTangentialForceZ,
    double& calculatedElem1AdditionalTorqueX,
    double& calculatedElem1AdditionalTorqueY,
    double& calculatedElem1AdditionalTorqueZ,
    double& calculatedElem1UnsymAdditionalTorqueX,
    double& calculatedElem1UnsymAdditionalTorqueY,
    double& calculatedElem1UnsymAdditionalTorqueZ,
    double& calculatedElem2AdditionalTorqueX,
    double& calculatedElem2AdditionalTorqueY,
    double& calculatedElem2AdditionalTorqueZ,
    double& calculatedElem2UnsymAdditionalTorqueX,
    double& calculatedElem2UnsymAdditionalTorqueY,
    double& calculatedElem2UnsymAdditionalTorqueZ,
    double& calculatedChargeMovedToElem1)
{
    // This is a complete base model. Contact radii are intentionally not used
    // in any constitutive equation; EDEM uses them only to retain the contact.
    (void)normalContactOverlap;
    (void)elem1ContactRadius;
    (void)elem2ContactRadius;

    const auto resetCalculatedOutputs = [&]()
    {
        calculatedNormalForceX = 0.0;
        calculatedNormalForceY = 0.0;
        calculatedNormalForceZ = 0.0;
        calculatedUnsymNormalForceX = 0.0;
        calculatedUnsymNormalForceY = 0.0;
        calculatedUnsymNormalForceZ = 0.0;
        calculatedTangentialForceX = 0.0;
        calculatedTangentialForceY = 0.0;
        calculatedTangentialForceZ = 0.0;
        calculatedUnsymTangentialForceX = 0.0;
        calculatedUnsymTangentialForceY = 0.0;
        calculatedUnsymTangentialForceZ = 0.0;
        calculatedElem1AdditionalTorqueX = 0.0;
        calculatedElem1AdditionalTorqueY = 0.0;
        calculatedElem1AdditionalTorqueZ = 0.0;
        calculatedElem1UnsymAdditionalTorqueX = 0.0;
        calculatedElem1UnsymAdditionalTorqueY = 0.0;
        calculatedElem1UnsymAdditionalTorqueZ = 0.0;
        calculatedElem2AdditionalTorqueX = 0.0;
        calculatedElem2AdditionalTorqueY = 0.0;
        calculatedElem2AdditionalTorqueZ = 0.0;
        calculatedElem2UnsymAdditionalTorqueX = 0.0;
        calculatedElem2UnsymAdditionalTorqueY = 0.0;
        calculatedElem2UnsymAdditionalTorqueZ = 0.0;
        calculatedChargeMovedToElem1 = 0.0;
    };
    resetCalculatedOutputs();
    const auto resetContactHistory = [&]()
    {
        tangentialPhysicalOverlapX = 0.0;
        tangentialPhysicalOverlapY = 0.0;
        tangentialPhysicalOverlapZ = 0.0;
        setPropertyValue(contactPropData, CONTACT_STATE_PROPERTY.c_str(), 0, 0.0);
        setVectorProperty(contactPropData, ROLLING_DISPLACEMENT_PROPERTY.c_str(),
                          CSimple3DVector());
        setPropertyValue(contactPropData, ACTUAL_TANGENTIAL_FORCE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, TANGENTIAL_FORCE_LIMIT_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, REPULSIVE_NORMAL_FORCE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, ADHESIVE_NORMAL_FORCE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, NET_NORMAL_FORCE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, CONTACT_PATCH_RADIUS_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, CONTACT_SLIP_SPEED_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, ROLLING_TORQUE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, ROLLING_TORQUE_LIMIT_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, EFFECTIVE_RADIUS_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, GEOMETRY_CURVATURE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, FIRST_PRINCIPAL_CURVATURE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, SECOND_PRINCIPAL_CURVATURE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, CURVATURE_CONFIDENCE_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, CURVATURE_STATUS_PROPERTY.c_str(), 0, 0.0);
        setPropertyValue(contactPropData, THEORETICAL_PULL_OFF_PROPERTY.c_str(), 0, 0.0);
    };

    const auto rejectNonFiniteState = [&]() -> NApi::ECalculateResult
    {
        resetCalculatedOutputs();
        resetContactHistory();
        return eError;
    };

    const double finiteModelInputs[] = {
        time, timestep,
        elem1Mass,
        elem1MoIX, elem1MoIY, elem1MoIZ,
        elem1ShearMod, elem2ShearMod,
        elem1Poisson, elem2Poisson,
        elem1PhysicalRadius,
        elem1PosX, elem1PosY, elem1PosZ,
        contactPointX, contactPointY, contactPointZ,
        elem1ContactPointVelX, elem1ContactPointVelY,
        elem1ContactPointVelZ,
        elem2ContactPointVelX, elem2ContactPointVelY,
        elem2ContactPointVelZ,
        elem1AngVelX, elem1AngVelY, elem1AngVelZ,
        elem2AngVelX, elem2AngVelY, elem2AngVelZ,
        coeffRest, staticFriction, rollingFriction,
        normalPhysicalOverlap,
        tangentialPhysicalOverlapX, tangentialPhysicalOverlapY,
        tangentialPhysicalOverlapZ
    };
    for (unsigned int input = 0;
         input < sizeof(finiteModelInputs) / sizeof(finiteModelInputs[0]);
         ++input)
    {
        if (!std::isfinite(finiteModelInputs[input]))
        {
            return rejectNonFiniteState();
        }
    }
    if (elem2IsSurf)
    {
        const double finiteSecondParticleInputs[] = {
            elem2Mass,
            elem2MoIX, elem2MoIY, elem2MoIZ,
            elem2PhysicalRadius
        };
        for (unsigned int input = 0;
             input < sizeof(finiteSecondParticleInputs) /
                     sizeof(finiteSecondParticleInputs[0]);
             ++input)
        {
            if (!std::isfinite(finiteSecondParticleInputs[input]))
            {
                return rejectNonFiniteState();
            }
        }
    }

    if (!isPositiveFinite(elem1PhysicalRadius) ||
        (elem2IsSurf && !isPositiveFinite(elem2PhysicalRadius)) ||
        !isPositiveFinite(elem1ShearMod) ||
        !isPositiveFinite(elem2ShearMod))
    {
        resetContactHistory();
        return eSuccess;
    }

    CSimple3DVector unitCPVect =
        CSimple3DPoint(contactPointX, contactPointY, contactPointZ) -
        CSimple3DPoint(elem1PosX, elem1PosY, elem1PosZ);
    const double contactDirectionLengthSquared = unitCPVect.lengthSquared();
    if (!isFiniteVector(unitCPVect) ||
        !std::isfinite(contactDirectionLengthSquared))
    {
        return rejectNonFiniteState();
    }
    if (contactDirectionLengthSquared <= VECTOR_EPS_SQUARED)
    {
        resetContactHistory();
        return eSuccess;
    }
    unitCPVect.normalise();
    if (!isFiniteVector(unitCPVect))
    {
        return rejectNonFiniteState();
    }

    const CSimple3DVector relVel =
        CSimple3DVector(elem1ContactPointVelX, elem1ContactPointVelY,
                        elem1ContactPointVelZ) -
        CSimple3DVector(elem2ContactPointVelX, elem2ContactPointVelY,
                        elem2ContactPointVelZ);
    const CSimple3DVector relVel_n = unitCPVect * unitCPVect.dot(relVel);
    const CSimple3DVector relVel_t = relVel - relVel_n;
    const CSimple3DVector angVel1(elem1AngVelX, elem1AngVelY, elem1AngVelZ);
    const CSimple3DVector angVel2(elem2AngVelX, elem2AngVelY, elem2AngVelZ);
    if (!isFiniteVector(relVel) || !isFiniteVector(relVel_n) ||
        !isFiniteVector(relVel_t) || !isFiniteVector(angVel1) ||
        !isFiniteVector(angVel2))
    {
        return rejectNonFiniteState();
    }

    // elem2IsSurf is true for a second particle surface and false for geometry.
    double geometryMeanCurvature = 0.0;
    double firstPrincipalCurvature = 0.0;
    double secondPrincipalCurvature = 0.0;
    double curvatureConfidence = 0.0;
    double curvatureStatus = CURVATURE_STATUS_PARTICLE_PARTICLE;
    double nEquivRadius = 0.0;
    if (elem2IsSurf)
    {
        nEquivRadius = safeEquivalentRadius(
            elem1PhysicalRadius, elem2PhysicalRadius);
    }
    else
    {
        CGeometryCurvatureList::SDefinition definition;
        const bool hasDefinition = elem2Type != 0 &&
            m_geometryCurvatures.getDefinition(elem2Type, definition);
        if (hasDefinition && definition.mode ==
                             CGeometryCurvatureList::eExplicit)
        {
            geometryMeanCurvature = definition.meanCurvature;
            firstPrincipalCurvature =
                definition.firstPrincipalCurvature;
            secondPrincipalCurvature =
                definition.secondPrincipalCurvature;
            curvatureConfidence = 1.0;
            const double scaledCurvature =
                geometryMeanCurvature * elem1PhysicalRadius;
            curvatureStatus = std::fabs(scaledCurvature) <= 1.0e-12
                ? CURVATURE_STATUS_EXPLICIT_FLAT
                : (scaledCurvature > 0.0
                    ? CURVATURE_STATUS_EXPLICIT_CONVEX
                    : CURVATURE_STATUS_EXPLICIT_CONCAVE);
        }
        else
        {
            curvatureStatus = CURVATURE_STATUS_AUTOMATIC_UNAVAILABLE;
            const std::map<string,
                NJkrCurvature::SGeometryCurvatureCache>::const_iterator
                geometryCache = elem2Type != 0
                    ? m_geometryCurvatureCaches.find(elem2Type)
                    : m_geometryCurvatureCaches.end();
            std::size_t localTriangleId = 0;
            if (geometryCache != m_geometryCurvatureCaches.end() &&
                resolveGeometryTriangle(
                    elem2Type, elem2Id, elem2Area,
                    elem2PosX, elem2PosY, elem2PosZ,
                    contactPointX, contactPointY, contactPointZ,
                    -unitCPVect.dx(), -unitCPVect.dy(), -unitCPVect.dz(),
                    elem2Orientation, localTriangleId) &&
                localTriangleId <
                    geometryCache->second.triangles.size())
            {
                // EDEM supplies a deck-global triangle ID, while Geometry
                // Manager 1.4 exposes only per-geometry local mesh buffers.
                // Resolve the ID from the triangle centroid/shape once and
                // retain the thread-safe mapping for subsequent contacts.
                const NJkrCurvature::STriangleCurvature& triangleCurvature =
                    geometryCache->second.triangles[
                        localTriangleId];
                if (triangleCurvature.valid && elem2Orientation != 0)
                {
                    bool finiteOrientation = true;
                    for (unsigned int component = 0; component < 9;
                         ++component)
                    {
                        if (!std::isfinite(elem2Orientation[component]))
                        {
                            finiteOrientation = false;
                            break;
                        }
                    }
                    if (!finiteOrientation)
                    {
                        return rejectNonFiniteState();
                    }

                    CSimple3DVector globalTriangleNormal(
                        elem2Orientation[0] * triangleCurvature.normal.x +
                        elem2Orientation[1] * triangleCurvature.normal.y +
                        elem2Orientation[2] * triangleCurvature.normal.z,
                        elem2Orientation[3] * triangleCurvature.normal.x +
                        elem2Orientation[4] * triangleCurvature.normal.y +
                        elem2Orientation[5] * triangleCurvature.normal.z,
                        elem2Orientation[6] * triangleCurvature.normal.x +
                        elem2Orientation[7] * triangleCurvature.normal.y +
                        elem2Orientation[8] * triangleCurvature.normal.z);
                    if (!isFiniteVector(globalTriangleNormal) ||
                        globalTriangleNormal.lengthSquared() <=
                            VECTOR_EPS_SQUARED)
                    {
                        return rejectNonFiniteState();
                    }
                    globalTriangleNormal.normalise();

                    const CSimple3DVector geometryToParticleNormal =
                        -unitCPVect;
                    const double contactSide = geometryToParticleNormal.dot(
                        globalTriangleNormal) >= 0.0 ? 1.0 : -1.0;
                    geometryMeanCurvature =
                        contactSide * triangleCurvature.meanCurvature;
                    const double contactPrincipalCurvature0 = contactSide *
                        triangleCurvature.firstPrincipalCurvature;
                    const double contactPrincipalCurvature1 = contactSide *
                        triangleCurvature.secondPrincipalCurvature;
                    firstPrincipalCurvature = std::max(
                        contactPrincipalCurvature0,
                        contactPrincipalCurvature1);
                    secondPrincipalCurvature = std::min(
                        contactPrincipalCurvature0,
                        contactPrincipalCurvature1);
                    curvatureConfidence = triangleCurvature.confidence;
                    const double scaledCurvature =
                        geometryMeanCurvature * elem1PhysicalRadius;
                    curvatureStatus = std::fabs(scaledCurvature) <= 1.0e-12
                        ? CURVATURE_STATUS_AUTOMATIC_FLAT
                        : (scaledCurvature > 0.0
                            ? CURVATURE_STATUS_AUTOMATIC_CONVEX
                            : CURVATURE_STATUS_AUTOMATIC_CONCAVE);
                }
            }
            if (curvatureStatus == CURVATURE_STATUS_AUTOMATIC_UNAVAILABLE &&
                !hasDefinition)
            {
                curvatureStatus = CURVATURE_STATUS_DEFAULT_FLAT;
            }
        }

        if (!NJkrCurvature::calculateParticleGeometryEquivalentRadius(
                elem1PhysicalRadius, geometryMeanCurvature,
                nEquivRadius))
        {
            resetCalculatedOutputs();
            resetContactHistory();
            setPropertyValue(contactPropData,
                CURVATURE_STATUS_PROPERTY.c_str(), 0,
                CURVATURE_STATUS_INVALID);
            return eError;
        }
    }
    double nEquivMass = elem1Mass;
    if (elem2IsSurf && isPositiveFinite(elem1Mass) && isPositiveFinite(elem2Mass) &&
        isPositiveFinite(elem1Mass + elem2Mass))
    {
        nEquivMass = elem1Mass * elem2Mass / (elem1Mass + elem2Mass);
    }

    const double nYoungsMod1 = 2.0 * (1.0 + elem1Poisson) * elem1ShearMod;
    const double nYoungsMod2 = 2.0 * (1.0 + elem2Poisson) * elem2ShearMod;
    if (!std::isfinite(nEquivRadius) || !std::isfinite(nEquivMass) ||
        !std::isfinite(nYoungsMod1) || !std::isfinite(nYoungsMod2))
    {
        return rejectNonFiniteState();
    }
    if (!isPositiveFinite(nEquivRadius) || !isPositiveFinite(nEquivMass) ||
        !isPositiveFinite(nYoungsMod1) || !isPositiveFinite(nYoungsMod2))
    {
        resetContactHistory();
        return eSuccess;
    }

    const double inverseYoungs =
        (1.0 - elem1Poisson * elem1Poisson) / nYoungsMod1 +
        (1.0 - elem2Poisson * elem2Poisson) / nYoungsMod2;
    const double inverseShear =
        (2.0 - elem1Poisson) / elem1ShearMod +
        (2.0 - elem2Poisson) / elem2ShearMod;
    if (!std::isfinite(inverseYoungs) || !std::isfinite(inverseShear))
    {
        return rejectNonFiniteState();
    }
    if (!isPositiveFinite(inverseYoungs) || !isPositiveFinite(inverseShear))
    {
        resetContactHistory();
        return eSuccess;
    }

    const double nEquivYoungsMod = 1.0 / inverseYoungs;
    const double nEquivShearMod = 1.0 / inverseShear;
    if (!std::isfinite(nEquivYoungsMod) || !std::isfinite(nEquivShearMod))
    {
        return rejectNonFiniteState();
    }
    double nSurfaceEnergy = m_cohesiveItems.getCohesion(elem1Type, elem2Type);
    if (!std::isfinite(nSurfaceEnergy))
    {
        return rejectNonFiniteState();
    }
    if (nSurfaceEnergy < 0.0)
    {
        nSurfaceEnergy = 0.0;
    }
    const double theoreticalPullOffForce = nSurfaceEnergy > 0.0
        ? 3.0 * PI * nSurfaceEnergy * nEquivRadius
        : 0.0;
    if (!std::isfinite(theoreticalPullOffForce))
    {
        return rejectNonFiniteState();
    }

    const double storedState = effectivePropertyValue(
        contactPropData, CONTACT_STATE_PROPERTY.c_str(), 0);
    if (!std::isfinite(storedState))
    {
        return rejectNonFiniteState();
    }
    bool contactEstablished = storedState > 0.5;
    double contactPatchRadius = 0.0;
    double criticalSeparation = 0.0;

    if (nSurfaceEnergy > 0.0)
    {
        if (!contactEstablished)
        {
            if (normalPhysicalOverlap < -OVERLAP_EPS)
            {
                resetContactHistory();
                return eSuccess;
            }
            contactEstablished = true;
        }

        if (!solveStableJkrPatchRadius(normalPhysicalOverlap, nEquivRadius,
                                       nEquivYoungsMod, nSurfaceEnergy,
                                       contactPatchRadius, criticalSeparation))
        {
            resetContactHistory();
            return eSuccess;
        }
    }
    else
    {
        if (normalPhysicalOverlap <= OVERLAP_EPS)
        {
            resetContactHistory();
            return eSuccess;
        }
        contactEstablished = true;
        contactPatchRadius = std::sqrt(nEquivRadius * normalPhysicalOverlap);
    }

    const double maximumPhysicalPatch = elem2IsSurf
        ? std::min(elem1PhysicalRadius, elem2PhysicalRadius)
        : elem1PhysicalRadius;
    contactPatchRadius = std::min(contactPatchRadius, maximumPhysicalPatch);
    if (!std::isfinite(contactPatchRadius))
    {
        return rejectNonFiniteState();
    }
    if (!isPositiveFinite(contactPatchRadius))
    {
        resetContactHistory();
        return eSuccess;
    }

    const double patchCubed = contactPatchRadius * contactPatchRadius *
                               contactPatchRadius;
    double hertzForce = 4.0 * nEquivYoungsMod * patchCubed /
                        (3.0 * nEquivRadius);
    double cohesionForce = nSurfaceEnergy > 0.0
        ? 4.0 * std::sqrt(PI * nSurfaceEnergy * nEquivYoungsMod * patchCubed)
        : 0.0;
    if (!std::isfinite(patchCubed) || !std::isfinite(hertzForce) ||
        !std::isfinite(cohesionForce))
    {
        return rejectNonFiniteState();
    }
    if (hertzForce < 0.0 || cohesionForce < 0.0)
    {
        resetContactHistory();
        return eSuccess;
    }

    double dampingRatio = 0.0;
    if (std::isfinite(coeffRest) && coeffRest < 1.0)
    {
        const double safeRestitution = std::max(coeffRest, 1.0e-12);
        const double restitutionLog = std::log(safeRestitution);
        dampingRatio = -restitutionLog /
            std::sqrt(restitutionLog * restitutionLog + PI * PI);
    }
    if (!std::isfinite(dampingRatio))
    {
        return rejectNonFiniteState();
    }

    // The JKR patch remains finite for negative physical overlap, so it also
    // controls normal and tangential stiffness during adhesive unloading.
    const double normalStiffness = 2.0 * nEquivYoungsMod * contactPatchRadius;
    const double normalDamping = 2.0 * std::sqrt(5.0 / 6.0) * dampingRatio *
        std::sqrt(normalStiffness * nEquivMass);
    const CSimple3DVector dissipativeNormalForce = -relVel_n * normalDamping;
    const CSimple3DVector elasticNormalForce =
        -unitCPVect * (hertzForce - cohesionForce);
    const CSimple3DVector actualNormalForce =
        elasticNormalForce + dissipativeNormalForce;

    if (!std::isfinite(normalStiffness) || !std::isfinite(normalDamping) ||
        !isFiniteVector(dissipativeNormalForce) ||
        !isFiniteVector(elasticNormalForce) ||
        !isFiniteVector(actualNormalForce))
    {
        return rejectNonFiniteState();
    }

    calculatedNormalForceX = actualNormalForce.dx();
    calculatedNormalForceY = actualNormalForce.dy();
    calculatedNormalForceZ = actualNormalForce.dz();
    calculatedUnsymNormalForceX = dissipativeNormalForce.dx();
    calculatedUnsymNormalForceY = dissipativeNormalForce.dy();
    calculatedUnsymNormalForceZ = dissipativeNormalForce.dz();

    CSimple3DVector tangentialOverlap(tangentialPhysicalOverlapX,
                                      tangentialPhysicalOverlapY,
                                      tangentialPhysicalOverlapZ);
    tangentialOverlap -= unitCPVect * tangentialOverlap.dot(unitCPVect);
    if (!isFiniteVector(tangentialOverlap))
    {
        return rejectNonFiniteState();
    }
    const double tangentialStiffness =
        8.0 * nEquivShearMod * contactPatchRadius;
    const double tangentialDamping =
        2.0 * std::sqrt(5.0 / 6.0) * dampingRatio *
        std::sqrt(tangentialStiffness * nEquivMass);
    const CSimple3DVector elasticTangentialForce =
        -tangentialOverlap * tangentialStiffness;
    const CSimple3DVector dampingTangentialForce =
        -relVel_t * tangentialDamping;
    const CSimple3DVector trialTangentialForce =
        elasticTangentialForce + dampingTangentialForce;
    const double tangentialForceLimit =
        std::max(0.0, staticFriction) * hertzForce;

    if (!std::isfinite(tangentialStiffness) ||
        !std::isfinite(tangentialDamping) ||
        !isFiniteVector(elasticTangentialForce) ||
        !isFiniteVector(dampingTangentialForce) ||
        !isFiniteVector(trialTangentialForce) ||
        !std::isfinite(tangentialForceLimit))
    {
        return rejectNonFiniteState();
    }

    CSimple3DVector actualTangentialForce = trialTangentialForce;
    CSimple3DVector dissipativeTangentialForce = dampingTangentialForce;
    bool tangentialSliding = false;
    const double trialTangentialMagnitude = trialTangentialForce.length();
    if (!std::isfinite(trialTangentialMagnitude))
    {
        return rejectNonFiniteState();
    }
    if (tangentialForceLimit <= 0.0)
    {
        tangentialSliding = trialTangentialMagnitude * trialTangentialMagnitude >
                            VECTOR_EPS_SQUARED;
        actualTangentialForce = CSimple3DVector();
        dissipativeTangentialForce = CSimple3DVector();
        tangentialOverlap = CSimple3DVector();
    }
    else if (trialTangentialMagnitude > tangentialForceLimit &&
        trialTangentialMagnitude * trialTangentialMagnitude > VECTOR_EPS_SQUARED)
    {
        tangentialSliding = true;
        actualTangentialForce = trialTangentialForce *
            (tangentialForceLimit / trialTangentialMagnitude);
        tangentialOverlap =
            -(actualTangentialForce - dampingTangentialForce) /
            tangentialStiffness;
        dissipativeTangentialForce = actualTangentialForce;
    }

    if (!isFiniteVector(actualTangentialForce) ||
        !isFiniteVector(dissipativeTangentialForce) ||
        !isFiniteVector(tangentialOverlap))
    {
        return rejectNonFiniteState();
    }

    calculatedTangentialForceX = actualTangentialForce.dx();
    calculatedTangentialForceY = actualTangentialForce.dy();
    calculatedTangentialForceZ = actualTangentialForce.dz();
    calculatedUnsymTangentialForceX = dissipativeTangentialForce.dx();
    calculatedUnsymTangentialForceY = dissipativeTangentialForce.dy();
    calculatedUnsymTangentialForceZ = dissipativeTangentialForce.dz();
    tangentialPhysicalOverlapX = tangentialOverlap.dx();
    tangentialPhysicalOverlapY = tangentialOverlap.dy();
    tangentialPhysicalOverlapZ = tangentialOverlap.dz();

    CSimple3DVector rollingDisplacement = getVectorProperty(
        contactPropData, ROLLING_DISPLACEMENT_PROPERTY.c_str());
    if (!isFiniteVector(rollingDisplacement))
    {
        return rejectNonFiniteState();
    }
    rollingDisplacement -= unitCPVect * rollingDisplacement.dot(unitCPVect);
    const CSimple3DVector relativeAngularVelocity = angVel1 - angVel2;
    const CSimple3DVector rollingAngularVelocity = relativeAngularVelocity -
        unitCPVect * relativeAngularVelocity.dot(unitCPVect);
    if (!isFiniteVector(rollingDisplacement) ||
        !isFiniteVector(relativeAngularVelocity) ||
        !isFiniteVector(rollingAngularVelocity))
    {
        return rejectNonFiniteState();
    }
    const double rollingRadius = elem2IsSurf
        ? safeEquivalentRadius(elem1PhysicalRadius, elem2PhysicalRadius)
        : elem1PhysicalRadius;
    const double positiveRollingFriction = std::max(0.0, rollingFriction);
    if (!std::isfinite(rollingRadius) ||
        !std::isfinite(positiveRollingFriction))
    {
        return rejectNonFiniteState();
    }

    double rollingStiffnessPerLength = 0.0;
    double rollingTorqueLimit = 0.0;
    if (positiveRollingFriction > 0.0 && isPositiveFinite(rollingRadius))
    {
        if (std::isfinite(timestep) && timestep > 0.0)
        {
            rollingDisplacement += rollingAngularVelocity *
                (rollingRadius * timestep);
            if (!isFiniteVector(rollingDisplacement))
            {
                return rejectNonFiniteState();
            }
        }

        const double coulombRollingLimit =
            positiveRollingFriction * rollingRadius * hertzForce;
        if (!std::isfinite(coulombRollingLimit))
        {
            return rejectNonFiniteState();
        }
        if (nSurfaceEnergy > 0.0)
        {
            const double zeroOverlapPatch = std::cbrt(
                4.0 * PI * nSurfaceEnergy * nEquivRadius * nEquivRadius /
                nEquivYoungsMod);
            // The normal law above has a minimum force of
            // -3*pi*gamma*R*, so keep the rolling scale consistent with that
            // analytical pull-off magnitude.
            const double normalLawPullOffForce =
                3.0 * PI * nSurfaceEnergy * nEquivRadius;
            if (!std::isfinite(zeroOverlapPatch) ||
                !std::isfinite(normalLawPullOffForce))
            {
                return rejectNonFiniteState();
            }
            if (isPositiveFinite(zeroOverlapPatch) &&
                isPositiveFinite(normalLawPullOffForce))
            {
                rollingStiffnessPerLength = 4.0 * normalLawPullOffForce *
                    std::pow(contactPatchRadius / zeroOverlapPatch, 1.5);
                const double adhesiveRollingLimit = rollingStiffnessPerLength *
                    positiveRollingFriction * rollingRadius;
                rollingTorqueLimit = std::min(coulombRollingLimit,
                                               adhesiveRollingLimit);
            }
        }
        else
        {
            rollingStiffnessPerLength =
                TYPE_C_ROLLING_STIFFNESS_FACTOR * normalStiffness *
                positiveRollingFriction * positiveRollingFriction * rollingRadius;
            rollingTorqueLimit = coulombRollingLimit;
        }
    }

    if (!std::isfinite(rollingStiffnessPerLength) ||
        !std::isfinite(rollingTorqueLimit))
    {
        return rejectNonFiniteState();
    }

    CSimple3DVector actualRollingTorque;
    CSimple3DVector dissipativeRollingTorque;
    bool rollingSlip = false;
    if (isPositiveFinite(rollingStiffnessPerLength) &&
        isPositiveFinite(rollingTorqueLimit))
    {
        const double rollingAngularStiffness =
            rollingStiffnessPerLength * rollingRadius;
        double moment1 = (elem1MoIX + elem1MoIY + elem1MoIZ) / 3.0;
        double moment2 = 0.0;
        if (elem2IsSurf)
        {
            moment2 = (elem2MoIX + elem2MoIY + elem2MoIZ) / 3.0;
        }
        if (!std::isfinite(rollingAngularStiffness) ||
            !std::isfinite(moment1) ||
            (elem2IsSurf && !std::isfinite(moment2)))
        {
            return rejectNonFiniteState();
        }
        double equivalentMoment = moment1;
        if (elem2IsSurf && isPositiveFinite(moment1) && isPositiveFinite(moment2))
        {
            equivalentMoment = moment1 * moment2 / (moment1 + moment2);
        }
        if (!std::isfinite(equivalentMoment))
        {
            return rejectNonFiniteState();
        }
        if (!isPositiveFinite(equivalentMoment))
        {
            equivalentMoment = 0.0;
        }

        const CSimple3DVector elasticRollingTorque =
            -rollingDisplacement * rollingStiffnessPerLength;
        const double rollingDamping = equivalentMoment > 0.0
            ? 2.0 * dampingRatio *
              std::sqrt(equivalentMoment * rollingAngularStiffness)
            : 0.0;
        const CSimple3DVector dampingRollingTorque =
            -rollingAngularVelocity * rollingDamping;
        const CSimple3DVector trialRollingTorque =
            elasticRollingTorque + dampingRollingTorque;
        const double trialRollingMagnitude = trialRollingTorque.length();

        if (!std::isfinite(rollingDamping) ||
            !isFiniteVector(elasticRollingTorque) ||
            !isFiniteVector(dampingRollingTorque) ||
            !isFiniteVector(trialRollingTorque) ||
            !std::isfinite(trialRollingMagnitude))
        {
            return rejectNonFiniteState();
        }

        actualRollingTorque = trialRollingTorque;
        dissipativeRollingTorque = dampingRollingTorque;
        if (trialRollingMagnitude > rollingTorqueLimit &&
            trialRollingMagnitude * trialRollingMagnitude > VECTOR_EPS_SQUARED)
        {
            rollingSlip = true;
            actualRollingTorque = trialRollingTorque *
                (rollingTorqueLimit / trialRollingMagnitude);
            rollingDisplacement =
                -(actualRollingTorque - dampingRollingTorque) /
                rollingStiffnessPerLength;
            dissipativeRollingTorque = actualRollingTorque;
        }
    }
    else
    {
        rollingDisplacement = CSimple3DVector();
        rollingTorqueLimit = 0.0;
    }

    if (!isFiniteVector(rollingDisplacement) ||
        !isFiniteVector(actualRollingTorque) ||
        !isFiniteVector(dissipativeRollingTorque) ||
        !std::isfinite(rollingTorqueLimit))
    {
        return rejectNonFiniteState();
    }

    setVectorProperty(contactPropData, ROLLING_DISPLACEMENT_PROPERTY.c_str(),
                      rollingDisplacement);
    calculatedElem1AdditionalTorqueX = actualRollingTorque.dx();
    calculatedElem1AdditionalTorqueY = actualRollingTorque.dy();
    calculatedElem1AdditionalTorqueZ = actualRollingTorque.dz();
    calculatedElem1UnsymAdditionalTorqueX = dissipativeRollingTorque.dx();
    calculatedElem1UnsymAdditionalTorqueY = dissipativeRollingTorque.dy();
    calculatedElem1UnsymAdditionalTorqueZ = dissipativeRollingTorque.dz();
    calculatedElem2AdditionalTorqueX = -actualRollingTorque.dx();
    calculatedElem2AdditionalTorqueY = -actualRollingTorque.dy();
    calculatedElem2AdditionalTorqueZ = -actualRollingTorque.dz();
    calculatedElem2UnsymAdditionalTorqueX = -dissipativeRollingTorque.dx();
    calculatedElem2UnsymAdditionalTorqueY = -dissipativeRollingTorque.dy();
    calculatedElem2UnsymAdditionalTorqueZ = -dissipativeRollingTorque.dz();

    // State is a bit mask: 1=established, 2=tangential sliding, 4=rolling slip.
    double contactState = contactEstablished ? 1.0 : 0.0;
    if (tangentialSliding)
    {
        contactState += 2.0;
    }
    if (rollingSlip)
    {
        contactState += 4.0;
    }
    const double actualTangentialMagnitude = actualTangentialForce.length();
    const double actualNormalMagnitude = actualNormalForce.length();
    const double contactSlipSpeed = relVel_t.length();
    const double actualRollingMagnitude = actualRollingTorque.length();
    if (!std::isfinite(contactState) ||
        !std::isfinite(actualTangentialMagnitude) ||
        !std::isfinite(actualNormalMagnitude) ||
        !std::isfinite(contactSlipSpeed) ||
        !std::isfinite(actualRollingMagnitude))
    {
        return rejectNonFiniteState();
    }
    setPropertyValue(contactPropData, CONTACT_STATE_PROPERTY.c_str(), 0, contactState);
    setPropertyValue(contactPropData, ACTUAL_TANGENTIAL_FORCE_PROPERTY.c_str(), 0,
                     actualTangentialMagnitude);
    setPropertyValue(contactPropData, TANGENTIAL_FORCE_LIMIT_PROPERTY.c_str(), 0,
                     tangentialForceLimit);
    setPropertyValue(contactPropData, REPULSIVE_NORMAL_FORCE_PROPERTY.c_str(), 0,
                     hertzForce);
    setPropertyValue(contactPropData, ADHESIVE_NORMAL_FORCE_PROPERTY.c_str(), 0,
                     cohesionForce);
    setPropertyValue(contactPropData, NET_NORMAL_FORCE_PROPERTY.c_str(), 0,
                     actualNormalMagnitude);
    setPropertyValue(contactPropData, CONTACT_PATCH_RADIUS_PROPERTY.c_str(), 0,
                     contactPatchRadius);
    setPropertyValue(contactPropData, CONTACT_SLIP_SPEED_PROPERTY.c_str(), 0,
                     contactSlipSpeed);
    setPropertyValue(contactPropData, ROLLING_TORQUE_PROPERTY.c_str(), 0,
                     actualRollingMagnitude);
    setPropertyValue(contactPropData, ROLLING_TORQUE_LIMIT_PROPERTY.c_str(), 0,
                     rollingTorqueLimit);
    setPropertyValue(contactPropData, EFFECTIVE_RADIUS_PROPERTY.c_str(), 0,
                     nEquivRadius);
    setPropertyValue(contactPropData, GEOMETRY_CURVATURE_PROPERTY.c_str(), 0,
                     geometryMeanCurvature);
    setPropertyValue(contactPropData, FIRST_PRINCIPAL_CURVATURE_PROPERTY.c_str(), 0,
                     firstPrincipalCurvature);
    setPropertyValue(contactPropData, SECOND_PRINCIPAL_CURVATURE_PROPERTY.c_str(), 0,
                     secondPrincipalCurvature);
    setPropertyValue(contactPropData, CURVATURE_CONFIDENCE_PROPERTY.c_str(), 0,
                     curvatureConfidence);
    setPropertyValue(contactPropData, CURVATURE_STATUS_PROPERTY.c_str(), 0,
                     curvatureStatus);
    setPropertyValue(contactPropData, THEORETICAL_PULL_OFF_PROPERTY.c_str(), 0,
                     theoreticalPullOffForce);

    if (!elem2IsSurf && elem2PropData != 0)
    {
        const bool hasAdhesion =
            elem2PropData->hasData(Adhesion_PROPERTY.c_str());
        const bool hasFriction =
            elem2PropData->hasData(Friction_PROPERTY.c_str());
        const double existingAdhesion = hasAdhesion
            ? effectivePropertyValue(elem2PropData, Adhesion_PROPERTY.c_str(), 0)
            : 0.0;
        const double existingFriction = hasFriction
            ? effectivePropertyValue(elem2PropData, Friction_PROPERTY.c_str(), 0)
            : 0.0;

        if ((hasAdhesion && !std::isfinite(existingAdhesion)) ||
            (hasFriction && !std::isfinite(existingFriction)))
        {
            if (hasAdhesion && !std::isfinite(existingAdhesion))
            {
                setPropertyValue(elem2PropData, Adhesion_PROPERTY.c_str(), 0, 0.0);
            }
            if (hasFriction && !std::isfinite(existingFriction))
            {
                setPropertyValue(elem2PropData, Friction_PROPERTY.c_str(), 0, 0.0);
            }
            return rejectNonFiniteState();
        }

        const double nextAdhesion = existingAdhesion + cohesionForce;
        const double nextFriction = existingFriction + actualTangentialMagnitude;
        if ((hasAdhesion && !std::isfinite(nextAdhesion)) ||
            (hasFriction && !std::isfinite(nextFriction)))
        {
            return rejectNonFiniteState();
        }

        // Commit both diagnostics only after both prospective sums validate.
        if (hasAdhesion)
        {
            setPropertyValue(elem2PropData, Adhesion_PROPERTY.c_str(), 0,
                             nextAdhesion);
        }
        if (hasFriction)
        {
            setPropertyValue(elem2PropData, Friction_PROPERTY.c_str(), 0,
                             nextFriction);
        }
    }

    return eSuccess;
}
