#include "JkrCurvature.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>

namespace
{
    const double VECTOR_EPS_SQUARED = 1.0e-30;
    const double MIN_RELATIVE_CURVATURE_FACTOR = 1.0e-6;
    const double PI = 3.14159265358979323846;

    struct SEdgeUse
    {
        unsigned int vertex0;
        unsigned int vertex1;
        unsigned int triangle;
        bool forward;

        bool operator<(const SEdgeUse& other) const
        {
            if (vertex0 != other.vertex0)
            {
                return vertex0 < other.vertex0;
            }
            if (vertex1 != other.vertex1)
            {
                return vertex1 < other.vertex1;
            }
            return triangle < other.triangle;
        }
    };

    struct SOrientationLink
    {
        unsigned int triangle;
        bool toggle;
    };

    struct SLogicalCorner
    {
        unsigned int sourceVertex;
        unsigned int patch;
        unsigned int triangle;
        unsigned int corner;

        bool operator<(const SLogicalCorner& other) const
        {
            if (sourceVertex != other.sourceVertex)
            {
                return sourceVertex < other.sourceVertex;
            }
            if (patch != other.patch)
            {
                return patch < other.patch;
            }
            if (triangle != other.triangle)
            {
                return triangle < other.triangle;
            }
            return corner < other.corner;
        }
    };

    unsigned int findRoot(unsigned int value,
                          std::vector<unsigned int>& parents)
    {
        unsigned int root = value;
        while (parents[root] != root)
        {
            root = parents[root];
        }
        while (parents[value] != value)
        {
            const unsigned int next = parents[value];
            parents[value] = root;
            value = next;
        }
        return root;
    }

    void unite(unsigned int first,
               unsigned int second,
               std::vector<unsigned int>& parents)
    {
        const unsigned int firstRoot = findRoot(first, parents);
        const unsigned int secondRoot = findRoot(second, parents);
        if (firstRoot != secondRoot)
        {
            parents[secondRoot] = firstRoot;
        }
    }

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

    bool solveLinear3x3(double matrix[3][3],
                        double rightHandSide[3],
                        double solution[3],
                        double& quality)
    {
        quality = 0.0;
        double maximumEntry = 0.0;
        for (unsigned int row = 0; row < 3; ++row)
        {
            for (unsigned int column = 0; column < 3; ++column)
            {
                maximumEntry = std::max(
                    maximumEntry, std::fabs(matrix[row][column]));
            }
        }
        if (!std::isfinite(maximumEntry) || maximumEntry <= 1.0e-15)
        {
            return false;
        }

        double minimumPivot = maximumEntry;
        for (unsigned int column = 0; column < 3; ++column)
        {
            unsigned int pivotRow = column;
            for (unsigned int row = column + 1; row < 3; ++row)
            {
                if (std::fabs(matrix[row][column]) >
                    std::fabs(matrix[pivotRow][column]))
                {
                    pivotRow = row;
                }
            }
            const double pivotMagnitude =
                std::fabs(matrix[pivotRow][column]);
            if (!std::isfinite(pivotMagnitude) ||
                pivotMagnitude <= maximumEntry * 1.0e-10)
            {
                return false;
            }
            minimumPivot = std::min(minimumPivot, pivotMagnitude);
            if (pivotRow != column)
            {
                for (unsigned int entry = column; entry < 3; ++entry)
                {
                    std::swap(matrix[column][entry], matrix[pivotRow][entry]);
                }
                std::swap(rightHandSide[column], rightHandSide[pivotRow]);
            }

            const double pivot = matrix[column][column];
            for (unsigned int row = column + 1; row < 3; ++row)
            {
                const double factor = matrix[row][column] / pivot;
                for (unsigned int entry = column; entry < 3; ++entry)
                {
                    matrix[row][entry] -= factor * matrix[column][entry];
                }
                rightHandSide[row] -= factor * rightHandSide[column];
            }
        }

        for (int row = 2; row >= 0; --row)
        {
            double value = rightHandSide[row];
            for (unsigned int column = static_cast<unsigned int>(row) + 1;
                 column < 3; ++column)
            {
                value -= matrix[row][column] * solution[column];
            }
            solution[row] = value / matrix[row][row];
            if (!std::isfinite(solution[row]))
            {
                return false;
            }
        }
        quality = std::min(1.0,
            10.0 * std::sqrt(minimumPivot / maximumEntry));
        return std::isfinite(quality);
    }

    bool estimatePrincipalCurvatures(
        unsigned int vertexIndex,
        const std::vector<NJkrCurvature::CVector3>& vertices,
        const std::vector<unsigned int>& neighbours,
        const NJkrCurvature::CVector3& normal,
        double meanCurvature,
        double& firstPrincipalCurvature,
        double& secondPrincipalCurvature,
        double& confidence)
    {
        firstPrincipalCurvature = meanCurvature;
        secondPrincipalCurvature = meanCurvature;
        confidence = 0.25;
        if (neighbours.size() < 3 || vertexIndex >= vertices.size())
        {
            return false;
        }

        NJkrCurvature::CVector3 reference = std::fabs(normal.z) < 0.8
            ? NJkrCurvature::CVector3(0.0, 0.0, 1.0)
            : NJkrCurvature::CVector3(1.0, 0.0, 0.0);
        NJkrCurvature::CVector3 tangent0 = cross(reference, normal);
        if (!normalise(tangent0))
        {
            return false;
        }
        NJkrCurvature::CVector3 tangent1 = cross(normal, tangent0);
        if (!normalise(tangent1))
        {
            return false;
        }

        double scaleSquared = 0.0;
        unsigned int usableNeighbours = 0;
        for (std::size_t neighbourIndex = 0;
             neighbourIndex < neighbours.size(); ++neighbourIndex)
        {
            if (neighbours[neighbourIndex] >= vertices.size())
            {
                continue;
            }
            const NJkrCurvature::CVector3 difference = subtract(
                vertices[neighbours[neighbourIndex]], vertices[vertexIndex]);
            const double tangentX = dot(difference, tangent0);
            const double tangentY = dot(difference, tangent1);
            const double radialSquared = tangentX * tangentX +
                                         tangentY * tangentY;
            if (std::isfinite(radialSquared) && radialSquared > 1.0e-30)
            {
                scaleSquared += radialSquared;
                ++usableNeighbours;
            }
        }
        if (usableNeighbours < 3)
        {
            return false;
        }
        const double scale = std::sqrt(
            scaleSquared / static_cast<double>(usableNeighbours));
        if (!std::isfinite(scale) || scale <= 1.0e-15)
        {
            return false;
        }

        double matrix[3][3] = {{0.0, 0.0, 0.0},
                               {0.0, 0.0, 0.0},
                               {0.0, 0.0, 0.0}};
        double rightHandSide[3] = {0.0, 0.0, 0.0};
        struct SSample
        {
            double row[3];
            double height;
            double weight;
        };
        std::vector<SSample> samples;
        samples.reserve(neighbours.size());
        for (std::size_t neighbourIndex = 0;
             neighbourIndex < neighbours.size(); ++neighbourIndex)
        {
            if (neighbours[neighbourIndex] >= vertices.size())
            {
                continue;
            }
            const NJkrCurvature::CVector3 difference = subtract(
                vertices[neighbours[neighbourIndex]], vertices[vertexIndex]);
            const double tangentX = dot(difference, tangent0) / scale;
            const double tangentY = dot(difference, tangent1) / scale;
            const double radialSquared = tangentX * tangentX +
                                         tangentY * tangentY;
            if (!std::isfinite(radialSquared) || radialSquared <= 1.0e-20)
            {
                continue;
            }
            SSample sample;
            sample.row[0] = 0.5 * tangentX * tangentX;
            sample.row[1] = tangentX * tangentY;
            sample.row[2] = 0.5 * tangentY * tangentY;
            sample.height = dot(difference, normal) / scale;
            sample.weight = 1.0 / (0.05 + radialSquared);
            if (!std::isfinite(sample.height) ||
                !std::isfinite(sample.weight))
            {
                continue;
            }
            samples.push_back(sample);
            for (unsigned int row = 0; row < 3; ++row)
            {
                rightHandSide[row] += sample.weight *
                    sample.row[row] * sample.height;
                for (unsigned int column = 0; column < 3; ++column)
                {
                    matrix[row][column] += sample.weight *
                        sample.row[row] * sample.row[column];
                }
            }
        }
        if (samples.size() < 3)
        {
            return false;
        }

        double coefficients[3] = {0.0, 0.0, 0.0};
        double solverQuality = 0.0;
        if (!solveLinear3x3(matrix, rightHandSide,
                            coefficients, solverQuality))
        {
            return false;
        }

        const double shape00 = -coefficients[0] / scale;
        const double shape01 = -coefficients[1] / scale;
        const double shape11 = -coefficients[2] / scale;
        const double deviation = std::sqrt(
            0.25 * (shape00 - shape11) * (shape00 - shape11) +
            shape01 * shape01);
        if (!std::isfinite(deviation))
        {
            return false;
        }
        firstPrincipalCurvature = meanCurvature + deviation;
        secondPrincipalCurvature = meanCurvature - deviation;

        double weightedResidual = 0.0;
        double weightedSignal = 0.0;
        double totalWeight = 0.0;
        for (std::size_t sampleIndex = 0;
             sampleIndex < samples.size(); ++sampleIndex)
        {
            const SSample& sample = samples[sampleIndex];
            const double predicted =
                sample.row[0] * coefficients[0] +
                sample.row[1] * coefficients[1] +
                sample.row[2] * coefficients[2];
            const double residual = predicted - sample.height;
            weightedResidual += sample.weight * residual * residual;
            weightedSignal += sample.weight * sample.height * sample.height;
            totalWeight += sample.weight;
        }
        const double residualScale = std::sqrt(
            weightedResidual / std::max(totalWeight, 1.0e-30));
        const double signalScale = std::sqrt(
            weightedSignal / std::max(totalWeight, 1.0e-30));
        const double residualQuality = 1.0 /
            (1.0 + residualScale / (signalScale + 1.0e-6));
        const double neighbourQuality = std::min(
            1.0, static_cast<double>(samples.size()) / 6.0);
        confidence = std::max(0.0, std::min(1.0,
            solverQuality * residualQuality * neighbourQuality));
        return std::isfinite(firstPrincipalCurvature) &&
               std::isfinite(secondPrincipalCurvature) &&
               std::isfinite(confidence);
    }

    void appendEdgeUse(unsigned int first,
                       unsigned int second,
                       unsigned int triangle,
                       std::vector<SEdgeUse>& edgeUses)
    {
        SEdgeUse edgeUse;
        edgeUse.vertex0 = std::min(first, second);
        edgeUse.vertex1 = std::max(first, second);
        edgeUse.triangle = triangle;
        edgeUse.forward = first < second;
        edgeUses.push_back(edgeUse);
    }

    bool createFeatureAwareMesh(
        const std::vector<NJkrCurvature::CVector3>& sourceVertices,
        const std::vector<NJkrCurvature::STriangle>& sourceTriangles,
        const NJkrCurvature::SCurvatureBuildOptions& options,
        std::vector<NJkrCurvature::CVector3>& vertices,
        std::vector<NJkrCurvature::STriangle>& triangles)
    {
        if ((options.separateFeatureEdges &&
             (!std::isfinite(options.featureAngleDegrees) ||
              options.featureAngleDegrees <= 0.0 ||
              options.featureAngleDegrees > 180.0)) ||
            sourceTriangles.size() >
                static_cast<std::size_t>(std::numeric_limits<unsigned int>::max()))
        {
            return false;
        }

        std::vector<bool> validTriangles(sourceTriangles.size(), false);
        std::vector<SEdgeUse> edgeUses;
        edgeUses.reserve(sourceTriangles.size() * 3);
        for (std::size_t triangleIndex = 0;
             triangleIndex < sourceTriangles.size(); ++triangleIndex)
        {
            const NJkrCurvature::STriangle& triangle =
                sourceTriangles[triangleIndex];
            if (triangle.vertex0 >= sourceVertices.size() ||
                triangle.vertex1 >= sourceVertices.size() ||
                triangle.vertex2 >= sourceVertices.size() ||
                triangle.vertex0 == triangle.vertex1 ||
                triangle.vertex1 == triangle.vertex2 ||
                triangle.vertex2 == triangle.vertex0)
            {
                continue;
            }

            const NJkrCurvature::CVector3 normal = cross(
                subtract(sourceVertices[triangle.vertex1],
                         sourceVertices[triangle.vertex0]),
                subtract(sourceVertices[triangle.vertex2],
                         sourceVertices[triangle.vertex0]));
            if (!finiteVector(normal) ||
                lengthSquared(normal) <= VECTOR_EPS_SQUARED)
            {
                continue;
            }
            validTriangles[triangleIndex] = true;
            appendEdgeUse(triangle.vertex0, triangle.vertex1,
                          static_cast<unsigned int>(triangleIndex), edgeUses);
            appendEdgeUse(triangle.vertex1, triangle.vertex2,
                          static_cast<unsigned int>(triangleIndex), edgeUses);
            appendEdgeUse(triangle.vertex2, triangle.vertex0,
                          static_cast<unsigned int>(triangleIndex), edgeUses);
        }

        std::sort(edgeUses.begin(), edgeUses.end());
        std::vector<std::vector<SOrientationLink> > orientationLinks(
            sourceTriangles.size());
        std::size_t edgeBegin = 0;
        while (edgeBegin < edgeUses.size())
        {
            std::size_t edgeEnd = edgeBegin + 1;
            while (edgeEnd < edgeUses.size() &&
                   edgeUses[edgeEnd].vertex0 == edgeUses[edgeBegin].vertex0 &&
                   edgeUses[edgeEnd].vertex1 == edgeUses[edgeBegin].vertex1)
            {
                ++edgeEnd;
            }
            if (edgeEnd - edgeBegin == 2)
            {
                const SEdgeUse& first = edgeUses[edgeBegin];
                const SEdgeUse& second = edgeUses[edgeBegin + 1];
                SOrientationLink firstLink;
                firstLink.triangle = second.triangle;
                firstLink.toggle = first.forward == second.forward;
                orientationLinks[first.triangle].push_back(firstLink);
                SOrientationLink secondLink;
                secondLink.triangle = first.triangle;
                secondLink.toggle = firstLink.toggle;
                orientationLinks[second.triangle].push_back(secondLink);
            }
            edgeBegin = edgeEnd;
        }

        std::vector<int> triangleFlips(sourceTriangles.size(), -1);
        for (std::size_t triangleIndex = 0;
             triangleIndex < sourceTriangles.size(); ++triangleIndex)
        {
            if (!validTriangles[triangleIndex] ||
                triangleFlips[triangleIndex] >= 0)
            {
                continue;
            }
            triangleFlips[triangleIndex] = 0;
            std::deque<unsigned int> pending;
            pending.push_back(static_cast<unsigned int>(triangleIndex));
            while (!pending.empty())
            {
                const unsigned int current = pending.front();
                pending.pop_front();
                for (std::size_t linkIndex = 0;
                     linkIndex < orientationLinks[current].size(); ++linkIndex)
                {
                    const SOrientationLink& link =
                        orientationLinks[current][linkIndex];
                    const int requiredFlip = triangleFlips[current] ^
                        (link.toggle ? 1 : 0);
                    if (triangleFlips[link.triangle] < 0)
                    {
                        triangleFlips[link.triangle] = requiredFlip;
                        pending.push_back(link.triangle);
                    }
                }
            }
        }

        std::vector<NJkrCurvature::STriangle> orientedTriangles =
            sourceTriangles;
        std::vector<NJkrCurvature::CVector3> triangleNormals(
            sourceTriangles.size());
        for (std::size_t triangleIndex = 0;
             triangleIndex < orientedTriangles.size(); ++triangleIndex)
        {
            if (!validTriangles[triangleIndex])
            {
                continue;
            }
            NJkrCurvature::STriangle& triangle =
                orientedTriangles[triangleIndex];
            if (triangleFlips[triangleIndex] == 1)
            {
                std::swap(triangle.vertex1, triangle.vertex2);
            }
            NJkrCurvature::CVector3 normal = cross(
                subtract(sourceVertices[triangle.vertex1],
                         sourceVertices[triangle.vertex0]),
                subtract(sourceVertices[triangle.vertex2],
                         sourceVertices[triangle.vertex0]));
            if (!normalise(normal))
            {
                validTriangles[triangleIndex] = false;
                continue;
            }
            triangleNormals[triangleIndex] = normal;
        }

        std::vector<unsigned int> parents(sourceTriangles.size());
        for (std::size_t triangleIndex = 0;
             triangleIndex < sourceTriangles.size(); ++triangleIndex)
        {
            parents[triangleIndex] = static_cast<unsigned int>(triangleIndex);
        }

        const double smoothDotThreshold = options.separateFeatureEdges
            ? std::cos(options.featureAngleDegrees * PI / 180.0)
            : -2.0;
        edgeBegin = 0;
        while (edgeBegin < edgeUses.size())
        {
            std::size_t edgeEnd = edgeBegin + 1;
            while (edgeEnd < edgeUses.size() &&
                   edgeUses[edgeEnd].vertex0 == edgeUses[edgeBegin].vertex0 &&
                   edgeUses[edgeEnd].vertex1 == edgeUses[edgeBegin].vertex1)
            {
                ++edgeEnd;
            }

            // Only a manifold edge shared by two consistently smooth faces
            // joins a patch. Boundaries and non-manifold edges remain split.
            if (edgeEnd - edgeBegin == 2)
            {
                const unsigned int firstTriangle = edgeUses[edgeBegin].triangle;
                const unsigned int secondTriangle = edgeUses[edgeBegin + 1].triangle;
                if (validTriangles[firstTriangle] &&
                    validTriangles[secondTriangle])
                {
                    double normalDot = dot(triangleNormals[firstTriangle],
                                           triangleNormals[secondTriangle]);
                    normalDot = std::max(-1.0, std::min(1.0, normalDot));
                    if (normalDot > smoothDotThreshold)
                    {
                        unite(firstTriangle, secondTriangle, parents);
                    }
                }
            }
            edgeBegin = edgeEnd;
        }

        triangles.assign(sourceTriangles.size(), NJkrCurvature::STriangle());
        std::vector<SLogicalCorner> logicalCorners;
        logicalCorners.reserve(sourceTriangles.size() * 3);
        for (std::size_t triangleIndex = 0;
             triangleIndex < sourceTriangles.size(); ++triangleIndex)
        {
            if (!validTriangles[triangleIndex])
            {
                continue;
            }
            const unsigned int patch = findRoot(
                static_cast<unsigned int>(triangleIndex), parents);
            const NJkrCurvature::STriangle& triangle =
                orientedTriangles[triangleIndex];
            const unsigned int sourceIndices[3] = {
                triangle.vertex0, triangle.vertex1, triangle.vertex2
            };
            for (unsigned int corner = 0; corner < 3; ++corner)
            {
                SLogicalCorner logicalCorner;
                logicalCorner.sourceVertex = sourceIndices[corner];
                logicalCorner.patch = patch;
                logicalCorner.triangle = static_cast<unsigned int>(triangleIndex);
                logicalCorner.corner = corner;
                logicalCorners.push_back(logicalCorner);
            }
        }

        std::sort(logicalCorners.begin(), logicalCorners.end());
        vertices.clear();
        vertices.reserve(logicalCorners.size());
        unsigned int previousSource = 0;
        unsigned int previousPatch = 0;
        unsigned int logicalVertex = 0;
        bool havePrevious = false;
        for (std::size_t cornerIndex = 0;
             cornerIndex < logicalCorners.size(); ++cornerIndex)
        {
            const SLogicalCorner& logicalCorner = logicalCorners[cornerIndex];
            if (!havePrevious ||
                logicalCorner.sourceVertex != previousSource ||
                logicalCorner.patch != previousPatch)
            {
                if (vertices.size() >=
                    static_cast<std::size_t>(
                        std::numeric_limits<unsigned int>::max()))
                {
                    return false;
                }
                vertices.push_back(sourceVertices[logicalCorner.sourceVertex]);
                logicalVertex = static_cast<unsigned int>(vertices.size() - 1);
                previousSource = logicalCorner.sourceVertex;
                previousPatch = logicalCorner.patch;
                havePrevious = true;
            }

            NJkrCurvature::STriangle& triangle =
                triangles[logicalCorner.triangle];
            if (logicalCorner.corner == 0)
            {
                triangle.vertex0 = logicalVertex;
            }
            else if (logicalCorner.corner == 1)
            {
                triangle.vertex1 = logicalVertex;
            }
            else
            {
                triangle.vertex2 = logicalVertex;
            }
        }
        return !vertices.empty();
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
        : meanCurvature(0.0), firstPrincipalCurvature(0.0),
          secondPrincipalCurvature(0.0), confidence(0.0), normal(),
          valid(false)
    {
    }

    SCurvatureBuildOptions::SCurvatureBuildOptions()
        : separateFeatureEdges(true), featureAngleDegrees(80.0)
    {
    }

    SGeometryCurvatureCache::SGeometryCurvatureCache()
        : triangles(), areaWeightedMeanCurvature(0.0),
          areaWeightedConfidence(0.0), valid(false)
    {
    }

    bool buildGeometryCurvatureCache(
        const std::vector<CVector3>& vertices,
        const std::vector<STriangle>& triangles,
        SGeometryCurvatureCache& cache)
    {
        return buildGeometryCurvatureCache(
            vertices, triangles, SCurvatureBuildOptions(), cache);
    }

    bool buildGeometryCurvatureCache(
        const std::vector<CVector3>& sourceVertices,
        const std::vector<STriangle>& sourceTriangles,
        const SCurvatureBuildOptions& options,
        SGeometryCurvatureCache& cache)
    {
        cache = SGeometryCurvatureCache();
        cache.triangles.resize(sourceTriangles.size());
        if (sourceVertices.empty() || sourceTriangles.empty())
        {
            return false;
        }

        for (std::size_t vertexIndex = 0; vertexIndex < sourceVertices.size();
             ++vertexIndex)
        {
            if (!finiteVector(sourceVertices[vertexIndex]))
            {
                return false;
            }
        }

        std::vector<CVector3> vertices;
        std::vector<STriangle> triangles;
        if (!createFeatureAwareMesh(sourceVertices, sourceTriangles, options,
                                    vertices, triangles))
        {
            return false;
        }

        std::vector<CVector3> vertexNormalSums(vertices.size());
        std::vector<CVector3> laplacianNumerators(vertices.size());
        std::vector<std::vector<unsigned int> > vertexNeighbours(
            vertices.size());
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
            vertexNeighbours[triangle.vertex0].push_back(triangle.vertex1);
            vertexNeighbours[triangle.vertex0].push_back(triangle.vertex2);
            vertexNeighbours[triangle.vertex1].push_back(triangle.vertex0);
            vertexNeighbours[triangle.vertex1].push_back(triangle.vertex2);
            vertexNeighbours[triangle.vertex2].push_back(triangle.vertex0);
            vertexNeighbours[triangle.vertex2].push_back(triangle.vertex1);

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
        std::vector<double> firstPrincipalCurvatures(vertices.size(), 0.0);
        std::vector<double> secondPrincipalCurvatures(vertices.size(), 0.0);
        std::vector<double> vertexConfidences(vertices.size(), 0.0);
        std::vector<CVector3> vertexNormals(vertices.size());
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
            vertexNormals[vertexIndex] = normal;
            validVertices[vertexIndex] = true;
        }

        for (std::size_t vertexIndex = 0; vertexIndex < vertices.size();
             ++vertexIndex)
        {
            std::vector<unsigned int>& neighbours =
                vertexNeighbours[vertexIndex];
            std::sort(neighbours.begin(), neighbours.end());
            neighbours.erase(
                std::unique(neighbours.begin(), neighbours.end()),
                neighbours.end());
        }
        for (std::size_t vertexIndex = 0; vertexIndex < vertices.size();
             ++vertexIndex)
        {
            if (!validVertices[vertexIndex])
            {
                continue;
            }
            const std::vector<unsigned int>& directNeighbours =
                vertexNeighbours[vertexIndex];
            std::vector<unsigned int> fittingNeighbours = directNeighbours;
            for (std::size_t neighbourIndex = 0;
                 neighbourIndex < directNeighbours.size(); ++neighbourIndex)
            {
                const unsigned int neighbour = directNeighbours[neighbourIndex];
                if (neighbour < vertexNeighbours.size())
                {
                    fittingNeighbours.insert(fittingNeighbours.end(),
                        vertexNeighbours[neighbour].begin(),
                        vertexNeighbours[neighbour].end());
                }
            }
            std::sort(fittingNeighbours.begin(), fittingNeighbours.end());
            fittingNeighbours.erase(std::remove(
                fittingNeighbours.begin(), fittingNeighbours.end(),
                static_cast<unsigned int>(vertexIndex)),
                fittingNeighbours.end());
            fittingNeighbours.erase(
                std::unique(fittingNeighbours.begin(),
                            fittingNeighbours.end()),
                fittingNeighbours.end());
            estimatePrincipalCurvatures(
                static_cast<unsigned int>(vertexIndex), vertices,
                fittingNeighbours,
                vertexNormals[vertexIndex], vertexCurvatures[vertexIndex],
                firstPrincipalCurvatures[vertexIndex],
                secondPrincipalCurvatures[vertexIndex],
                vertexConfidences[vertexIndex]);
        }

        double weightedCurvature = 0.0;
        double weightedConfidence = 0.0;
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
            double firstPrincipalSum = 0.0;
            double secondPrincipalSum = 0.0;
            double confidenceSum = 0.0;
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
                    firstPrincipalSum +=
                        firstPrincipalCurvatures[indices[corner]];
                    secondPrincipalSum +=
                        secondPrincipalCurvatures[indices[corner]];
                    confidenceSum += vertexConfidences[indices[corner]];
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
            triangleResult.firstPrincipalCurvature =
                firstPrincipalSum / count;
            triangleResult.secondPrincipalCurvature =
                secondPrincipalSum / count;
            triangleResult.confidence = confidenceSum / count;
            triangleResult.valid = std::isfinite(triangleResult.meanCurvature) &&
                                   std::isfinite(
                                       triangleResult.firstPrincipalCurvature) &&
                                   std::isfinite(
                                       triangleResult.secondPrincipalCurvature) &&
                                   std::isfinite(triangleResult.confidence) &&
                                   finiteVector(triangleResult.normal);
            if (triangleResult.valid)
            {
                weightedCurvature += triangleResult.meanCurvature *
                                     triangleAreas[triangleIndex];
                weightedConfidence += triangleResult.confidence *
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
        cache.areaWeightedConfidence = weightedConfidence / validArea;
        cache.valid = std::isfinite(cache.areaWeightedMeanCurvature) &&
                      std::isfinite(cache.areaWeightedConfidence);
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
