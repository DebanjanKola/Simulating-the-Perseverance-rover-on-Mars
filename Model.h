#pragma once
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include "Mesh.h"
#include "stb_image.h"
#include <iostream>
#include <string>
#include <vector>
#include <array>
#include <unordered_map>
#include <algorithm>
#include <cmath>

inline glm::mat4 aiMatrix4x4ToGlm(const aiMatrix4x4* from) {
    return glm::mat4(
        (float)from->a1, (float)from->b1, (float)from->c1, (float)from->d1,
        (float)from->a2, (float)from->b2, (float)from->c2, (float)from->d2,
        (float)from->a3, (float)from->b3, (float)from->c3, (float)from->d3,
        (float)from->a4, (float)from->b4, (float)from->c4, (float)from->d4
    );
}

enum RoverPartType {
    PART_CHASSIS     = 0,
    PART_WHEEL       = 1, // Spins around axle (+X), steers (+Y on corners), and translates vertically (+Y)
    PART_STEER_STRUT = 2  // Steers (+Y on corners) and translates vertically (+Y) with wheel, does NOT spin
};

struct ArticulatedPart {
    Mesh          mesh;
    RoverPartType partType   = PART_CHASSIS;
    int           wheelIndex = -1; // 0:FL, 1:FR, 2:ML, 3:MR, 4:RL, 5:RR
};

struct WheelCylinderSpec {
    glm::vec3 axleCenter = glm::vec3(0.0f);
    float     radius     = 0.26f;
    float     halfWidthX = 0.14f;
    float     bottomY    = 0.0f;
    bool      valid      = false;
};

class Model {
public:
    std::vector<ArticulatedPart> articulatedParts;

    // Overall Rover Model-Space AABB
    glm::vec3 modelBoundsMin  = glm::vec3( 1e9f);
    glm::vec3 modelBoundsMax  = glm::vec3(-1e9f);
    glm::vec3 modelDimensions = glm::vec3(1.0f);
    float groundClearanceOffset = 0.0f;
    float detectedWheelRadius   = 0.26f;

    // Exact 6 wheel centers and cylindrical specs in Rover-Root Space:
    // 0: Front-Left, 1: Front-Right, 2: Mid-Left, 3: Mid-Right, 4: Rear-Left, 5: Rear-Right
    std::array<glm::vec3, 6>         wheelCentersModelSpace;
    std::array<WheelCylinderSpec, 6> wheelSpecs;
    std::array<bool, 6>              wheelDetected = { false, false, false, false, false, false };
    int totalWheelTrianglesClassified = 0;

    Model(std::string const &path) {
        wheelCentersModelSpace[0] = glm::vec3(-1.05f, 0.26f, -1.15f);
        wheelCentersModelSpace[1] = glm::vec3( 1.05f, 0.26f, -1.15f);
        wheelCentersModelSpace[2] = glm::vec3(-1.18f, 0.26f,  0.00f);
        wheelCentersModelSpace[3] = glm::vec3( 1.18f, 0.26f,  0.00f);
        wheelCentersModelSpace[4] = glm::vec3(-1.05f, 0.26f,  1.15f);
        wheelCentersModelSpace[5] = glm::vec3( 1.05f, 0.26f,  1.15f);

        loadModel(path);
    }

    void Draw(unsigned int shaderProgram,
              const glm::mat4& roverRootWorldMatrix,
              float wheelRollAngleRad,
              float steeringAngleRad,
              const std::vector<float>& wheelOffsets = std::vector<float>()) {

        std::array<glm::mat4, 6> wheelWorldMatrices;
        std::array<glm::mat4, 6> strutWorldMatrices;

        for (int w = 0; w < 6; ++w) {
            float dy = (w < (int)wheelOffsets.size()) ? wheelOffsets[w] : 0.0f;
            bool isFront = (w == 0 || w == 1);
            bool isRear  = (w == 4 || w == 5);
            float appliedSteer = isFront ? steeringAngleRad : (isRear ? -steeringAngleRad : 0.0f);
            glm::vec3 pivot = wheelCentersModelSpace[w];

            // 1. Steering Strut / Yoke Matrix (Vertical Suspension Travel + Corner Kingpin Steering)
            glm::mat4 strutAnim(1.0f);
            strutAnim = glm::translate(strutAnim, glm::vec3(0.0f, dy, 0.0f));
            if (isFront || isRear) {
                strutAnim = glm::translate(strutAnim, pivot);
                strutAnim = glm::rotate(strutAnim, appliedSteer, glm::vec3(0.0f, 1.0f, 0.0f));
                strutAnim = glm::translate(strutAnim, -pivot);
            }
            strutWorldMatrices[w] = roverRootWorldMatrix * strutAnim;

            // 2. Rotating Wheel Matrix (Vertical Travel + Corner Steering + True Centered Axle Rolling)
            glm::mat4 wheelAnim = strutAnim;
            wheelAnim = glm::translate(wheelAnim, pivot);
            wheelAnim = glm::rotate(wheelAnim, -wheelRollAngleRad, glm::vec3(1.0f, 0.0f, 0.0f));
            wheelAnim = glm::translate(wheelAnim, -pivot);
            wheelWorldMatrices[w] = roverRootWorldMatrix * wheelAnim;
        }

        int modelLoc = glGetUniformLocation(shaderProgram, "model");
        for (const auto& part : articulatedParts) {
            if (part.partType == PART_WHEEL && part.wheelIndex >= 0 && part.wheelIndex < 6) {
                glUniformMatrix4fv(modelLoc, 1, GL_FALSE, glm::value_ptr(wheelWorldMatrices[part.wheelIndex]));
            } else if (part.partType == PART_STEER_STRUT && part.wheelIndex >= 0 && part.wheelIndex < 6) {
                glUniformMatrix4fv(modelLoc, 1, GL_FALSE, glm::value_ptr(strutWorldMatrices[part.wheelIndex]));
            } else {
                glUniformMatrix4fv(modelLoc, 1, GL_FALSE, glm::value_ptr(roverRootWorldMatrix));
            }
            part.mesh.Draw(shaderProgram);
        }
    }

private:
    struct RawLoadedMesh {
        std::vector<Vertex>       vertices;
        std::vector<unsigned int> indices;
        MaterialProps             material;
        std::string               nodeName;
        std::string               meshName;
    };

    void loadModel(std::string const &path) {
        Assimp::Importer importer;
        const aiScene* scene = importer.ReadFile(
            path,
            aiProcess_Triangulate |
            aiProcess_GenSmoothNormals |
            aiProcess_FlipUVs
        );

        if (!scene || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) || !scene->mRootNode) {
            std::cerr << "[Model] Assimp could not load '" << path << "': "
                      << importer.GetErrorString()
                      << "\n[Model] Using procedural Perseverance fallback." << std::endl;
            buildProceduralPerseveranceFallback();
            return;
        }

        // 1. Traverse Assimp hierarchy and bake all vertices/normals into unified Rover-Root Space
        std::vector<RawLoadedMesh> rawMeshes;
        modelBoundsMin = glm::vec3( 1e9f);
        modelBoundsMax = glm::vec3(-1e9f);
        collectMeshesInModelSpace(scene->mRootNode, scene, glm::mat4(1.0f), rawMeshes);

        modelDimensions = modelBoundsMax - modelBoundsMin;
        if (modelBoundsMin.y < 1e8f) {
            groundClearanceOffset = -modelBoundsMin.y;
        }

        // 2. Initial pass to locate the 6 wheel cylinders
        detectSixWheelCylinders(rawMeshes);

        // 3. Segment meshes into wheels, steering brackets, and chassis, then lock each wheel's
        //    axle pivot to the exact geometric bounding-box center of its segmented wheel vertices
        //    so spinning produces ZERO eccentric vertical wobble!
        segmentMeshesIntoArticulatedParts(rawMeshes);

        std::cout << "[Model] Loaded '" << path << "' | Batched Draw Calls: " << articulatedParts.size()
                  << " | Classified Wheel Triangles: " << totalWheelTrianglesClassified
                  << " | Exact Wheel Radius: " << detectedWheelRadius << " m" << std::endl;
    }

    void collectMeshesInModelSpace(aiNode* node,
                                   const aiScene* scene,
                                   const glm::mat4& parentTransform,
                                   std::vector<RawLoadedMesh>& outRawMeshes) {
        glm::mat4 accumTransform = parentTransform * aiMatrix4x4ToGlm(&node->mTransformation);
        glm::mat3 normalMatrix   = glm::mat3(glm::transpose(glm::inverse(accumTransform)));

        for (unsigned int i = 0; i < node->mNumMeshes; ++i) {
            aiMesh* mesh = scene->mMeshes[node->mMeshes[i]];
            RawLoadedMesh rm;
            rm.nodeName = node->mName.C_Str();
            rm.meshName = mesh->mName.C_Str();
            rm.material = extractMaterial(mesh, scene);
            rm.vertices.reserve(mesh->mNumVertices);

            for (unsigned int vIdx = 0; vIdx < mesh->mNumVertices; ++vIdx) {
                Vertex vert;
                glm::vec3 localPos(mesh->mVertices[vIdx].x, mesh->mVertices[vIdx].y, mesh->mVertices[vIdx].z);
                vert.Position = glm::vec3(accumTransform * glm::vec4(localPos, 1.0f));

                if (mesh->HasNormals()) {
                    glm::vec3 localNorm(mesh->mNormals[vIdx].x, mesh->mNormals[vIdx].y, mesh->mNormals[vIdx].z);
                    glm::vec3 n = normalMatrix * localNorm;
                    vert.Normal = (glm::length(n) > 1e-6f) ? glm::normalize(n) : glm::vec3(0.0f, 1.0f, 0.0f);
                } else {
                    vert.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
                }

                if (mesh->mTextureCoords[0]) {
                    vert.TexCoords = glm::vec2(mesh->mTextureCoords[0][vIdx].x, mesh->mTextureCoords[0][vIdx].y);
                } else {
                    vert.TexCoords = glm::vec2(0.0f, 0.0f);
                }

                modelBoundsMin = glm::min(modelBoundsMin, vert.Position);
                modelBoundsMax = glm::max(modelBoundsMax, vert.Position);
                rm.vertices.push_back(vert);
            }

            for (unsigned int fIdx = 0; fIdx < mesh->mNumFaces; ++fIdx) {
                const aiFace& face = mesh->mFaces[fIdx];
                if (face.mNumIndices == 3) {
                    rm.indices.push_back(face.mIndices[0]);
                    rm.indices.push_back(face.mIndices[1]);
                    rm.indices.push_back(face.mIndices[2]);
                }
            }

            if (!rm.indices.empty()) {
                outRawMeshes.push_back(std::move(rm));
            }
        }

        for (unsigned int c = 0; c < node->mNumChildren; ++c) {
            collectMeshesInModelSpace(node->mChildren[c], scene, accumTransform, outRawMeshes);
        }
    }

    int getWheelZone(float x, float z) const {
        float xMid  = 0.5f * (modelBoundsMin.x + modelBoundsMax.x);
        float zMid  = 0.5f * (modelBoundsMin.z + modelBoundsMax.z);
        float zSpan = std::max(0.5f, modelDimensions.z);

        bool isRight = (x >= xMid);
        float relZ   = (z - zMid) / zSpan;

        if (relZ < -0.15f) return isRight ? 1 : 0; // 0: Front-Left, 1: Front-Right
        if (relZ >  0.15f) return isRight ? 5 : 4; // 4: Rear-Left,  5: Rear-Right
        return isRight ? 3 : 2;                    // 2: Mid-Left,   3: Mid-Right
    }

    void detectSixWheelCylinders(const std::vector<RawLoadedMesh>& rawMeshes) {
        float H = std::max(0.5f, modelDimensions.y);
        float bottomSliceMaxY = modelBoundsMin.y + 0.085f * H;

        std::array<float, 6> lowMinY, lowMinX, lowMaxX, lowMinZ, lowMaxZ;
        std::array<int, 6>   lowCount;
        for (int w = 0; w < 6; ++w) {
            lowMinY[w]  =  1e9f;
            lowMinX[w]  =  1e9f;
            lowMaxX[w]  = -1e9f;
            lowMinZ[w]  =  1e9f;
            lowMaxZ[w]  = -1e9f;
            lowCount[w] = 0;
        }

        // Pass 1: Find the exact bottom tread contact patch of each of the 6 tires
        for (const auto& rm : rawMeshes) {
            for (const auto& v : rm.vertices) {
                if (v.Position.y <= bottomSliceMaxY) {
                    int w = getWheelZone(v.Position.x, v.Position.z);
                    lowMinY[w] = std::min(lowMinY[w], v.Position.y);
                    lowMinX[w] = std::min(lowMinX[w], v.Position.x);
                    lowMaxX[w] = std::max(lowMaxX[w], v.Position.x);
                    lowMinZ[w] = std::min(lowMinZ[w], v.Position.z);
                    lowMaxZ[w] = std::max(lowMaxZ[w], v.Position.z);
                    lowCount[w]++;
                }
            }
        }

        // Pass 2: Measure the fore-aft cylinder diameter across the lower-to-mid wheel height
        std::array<float, 6> zMinEq, zMaxEq, cxArr, tireHalfWArr, czApproxArr;
        std::array<int, 6>   eqCount;
        for (int w = 0; w < 6; ++w) {
            zMinEq[w]       =  1e9f;
            zMaxEq[w]       = -1e9f;
            eqCount[w]      = 0;
            cxArr[w]        = 0.5f * (lowMinX[w] + lowMaxX[w]);
            tireHalfWArr[w] = std::max(0.06f, 0.5f * (lowMaxX[w] - lowMinX[w]));
            czApproxArr[w]  = 0.5f * (lowMinZ[w] + lowMaxZ[w]);
        }

        for (const auto& rm : rawMeshes) {
            for (const auto& v : rm.vertices) {
                int w = getWheelZone(v.Position.x, v.Position.z);
                if (lowCount[w] == 0) continue;
                float sliceMinY = lowMinY[w] + 0.04f * H;
                float sliceMaxY = lowMinY[w] + 0.18f * H;
                if (v.Position.y >= sliceMinY && v.Position.y <= sliceMaxY &&
                    std::abs(v.Position.x - cxArr[w]) <= tireHalfWArr[w] * 0.85f &&
                    std::abs(v.Position.z - czApproxArr[w]) <= 0.20f * modelDimensions.z) {
                    zMinEq[w] = std::min(zMinEq[w], v.Position.z);
                    zMaxEq[w] = std::max(zMaxEq[w], v.Position.z);
                    eqCount[w]++;
                }
            }
        }

        float avgRadiusSum = 0.0f;
        int   validWheels  = 0;
        for (int w = 0; w < 6; ++w) {
            if (lowCount[w] == 0) continue;
            float diameter = (eqCount[w] > 8) ? (zMaxEq[w] - zMinEq[w]) : (0.24f * H);
            float radius   = std::clamp(0.5f * diameter, 0.08f * H, 0.18f * H);
            float cz       = (eqCount[w] > 8) ? (0.5f * (zMinEq[w] + zMaxEq[w])) : czApproxArr[w];
            float cy       = lowMinY[w] + radius;

            wheelSpecs[w].axleCenter  = glm::vec3(cxArr[w], cy, cz);
            wheelSpecs[w].radius      = radius;
            wheelSpecs[w].halfWidthX  = tireHalfWArr[w];
            wheelSpecs[w].bottomY     = lowMinY[w];
            wheelSpecs[w].valid       = true;

            wheelCentersModelSpace[w] = wheelSpecs[w].axleCenter;
            wheelDetected[w]          = true;
            avgRadiusSum += radius;
            validWheels++;
        }

        if (validWheels > 0) {
            detectedWheelRadius = avgRadiusSum / (float)validWheels;
        }
    }

    void segmentMeshesIntoArticulatedParts(const std::vector<RawLoadedMesh>& rawMeshes) {
        articulatedParts.clear();
        totalWheelTrianglesClassified = 0;

        // Track the exact 3D bounding box of the segmented vertices for each of the 6 wheels
        std::array<glm::vec3, 6> segWheelMin;
        std::array<glm::vec3, 6> segWheelMax;
        std::array<int, 6>       segWheelVertCount;
        for (int w = 0; w < 6; ++w) {
            segWheelMin[w]       = glm::vec3( 1e9f);
            segWheelMax[w]       = glm::vec3(-1e9f);
            segWheelVertCount[w] = 0;
        }

        for (const auto& rm : rawMeshes) {
            size_t numTris = rm.indices.size() / 3;
            if (numTris == 0) continue;

            std::string combinedName = rm.nodeName + "_" + rm.meshName;
            std::transform(combinedName.begin(), combinedName.end(), combinedName.begin(), ::tolower);
            bool namedWheel = (combinedName.find("wheel") != std::string::npos ||
                               combinedName.find("tire")  != std::string::npos ||
                               combinedName.find("rim")   != std::string::npos);
            bool namedSus   = (combinedName.find("rocker")  != std::string::npos ||
                               combinedName.find("bogie")   != std::string::npos ||
                               combinedName.find("chassis") != std::string::npos ||
                               combinedName.find("body")    != std::string::npos);

            std::array<std::vector<unsigned int>, 13> bucketIndices;

            for (size_t t = 0; t < numTris; ++t) {
                unsigned int i0 = rm.indices[t * 3 + 0];
                unsigned int i1 = rm.indices[t * 3 + 1];
                unsigned int i2 = rm.indices[t * 3 + 2];

                const glm::vec3& p0 = rm.vertices[i0].Position;
                const glm::vec3& p1 = rm.vertices[i1].Position;
                const glm::vec3& p2 = rm.vertices[i2].Position;
                glm::vec3 centroid  = (p0 + p1 + p2) * (1.0f / 3.0f);

                int assignedBucket = 12; // Default: PART_CHASSIS
                int w = getWheelZone(centroid.x, centroid.z);

                if (wheelSpecs[w].valid) {
                    const glm::vec3& C = wheelSpecs[w].axleCenter;
                    float R            = wheelSpecs[w].radius;
                    float halfW        = wheelSpecs[w].halfWidthX;

                    auto radialDistSqYZ = [&](const glm::vec3& p) {
                        float dy = p.y - C.y;
                        float dz = p.z - C.z;
                        return dy * dy + dz * dz;
                    };

                    float rCentroidSq = radialDistSqYZ(centroid);
                    float maxVertRSq  = std::max({radialDistSqYZ(p0), radialDistSqYZ(p1), radialDistSqYZ(p2)});
                    float dxCentroid  = std::abs(centroid.x - C.x);

                    bool insideWheelCylinder =
                        (rCentroidSq <= (R * 1.05f) * (R * 1.05f)) &&
                        (maxVertRSq  <= (R * 1.10f) * (R * 1.10f)) &&
                        (dxCentroid  <= halfW * 1.14f);

                    if (namedWheel && !namedSus && rCentroidSq <= (R * 1.18f) * (R * 1.18f) && dxCentroid <= halfW * 1.25f) {
                        insideWheelCylinder = true;
                    }

                    if (insideWheelCylinder) {
                        assignedBucket = w;
                        totalWheelTrianglesClassified++;
                    } else {
                        bool insideSteerBracket =
                            (rCentroidSq > (R * 1.02f) * (R * 1.02f) && rCentroidSq <= (R * 1.75f) * (R * 1.75f)) &&
                            (centroid.y >= C.y - R * 0.35f && centroid.y <= C.y + R * 1.65f) &&
                            (std::abs(centroid.z - C.z) <= R * 1.25f) &&
                            (dxCentroid <= halfW * 1.65f);

                        if (insideSteerBracket) {
                            assignedBucket = 6 + w;
                        }
                    }
                }

                bucketIndices[assignedBucket].push_back(i0);
                bucketIndices[assignedBucket].push_back(i1);
                bucketIndices[assignedBucket].push_back(i2);
            }

            for (int b = 0; b < 13; ++b) {
                if (bucketIndices[b].empty()) continue;

                std::vector<Vertex>       subVerts;
                std::vector<unsigned int> subInds;
                std::vector<int>          remap(rm.vertices.size(), -1);

                subInds.reserve(bucketIndices[b].size());
                for (unsigned int oldIdx : bucketIndices[b]) {
                    if (remap[oldIdx] == -1) {
                        remap[oldIdx] = static_cast<int>(subVerts.size());
                        const Vertex& v = rm.vertices[oldIdx];
                        subVerts.push_back(v);
                        if (b < 6) {
                            segWheelMin[b] = glm::min(segWheelMin[b], v.Position);
                            segWheelMax[b] = glm::max(segWheelMax[b], v.Position);
                            segWheelVertCount[b]++;
                        }
                    }
                    subInds.push_back(static_cast<unsigned int>(remap[oldIdx]));
                }

                ArticulatedPart part{
                    Mesh(std::move(subVerts), std::move(subInds), rm.material),
                    (b < 6) ? PART_WHEEL : ((b < 12) ? PART_STEER_STRUT : PART_CHASSIS),
                    (b < 6) ? b : ((b < 12) ? (b - 6) : -1)
                };
                articulatedParts.push_back(std::move(part));
            }
        }

        // CRITICAL FIX: Lock each wheel's rotation pivot (axleCenter), radius, and bottomY
        // to the EXACT bounding-box center of its segmented wheel mesh!
        // This guarantees zero eccentric vertical wobble as the wheel rotates through 360 degrees.
        float radiusSum = 0.0f;
        int   countW    = 0;
        for (int w = 0; w < 6; ++w) {
            if (segWheelVertCount[w] > 0) {
                glm::vec3 exactCenter = 0.5f * (segWheelMin[w] + segWheelMax[w]);
                glm::vec3 exactSize   = segWheelMax[w] - segWheelMin[w];
                // A cylinder spinning around X has radius equal to half its YZ diameter
                float exactRadius     = 0.25f * (exactSize.y + exactSize.z);

                wheelSpecs[w].axleCenter  = exactCenter;
                wheelSpecs[w].radius      = exactRadius;
                wheelSpecs[w].bottomY     = exactCenter.y - exactRadius;
                wheelSpecs[w].halfWidthX  = 0.5f * exactSize.x;
                wheelCentersModelSpace[w] = exactCenter;

                radiusSum += exactRadius;
                countW++;
            }
        }
        if (countW > 0) {
            detectedWheelRadius = radiusSum / (float)countW;
        }
    }

    unsigned int loadMaterialTexture(const aiScene* scene, const aiMaterial* mat, aiTextureType type) {
        if (mat->GetTextureCount(type) == 0) return 0;
        aiString str;
        if (mat->GetTexture(type, 0, &str) != AI_SUCCESS) return 0;

        const aiTexture* embeddedTex = scene->GetEmbeddedTexture(str.C_Str());
        if (!embeddedTex) return 0;

        unsigned int texID = 0;
        glGenTextures(1, &texID);
        glBindTexture(GL_TEXTURE_2D, texID);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        int width = 0, height = 0, channels = 0;
        unsigned char* data = nullptr;
        stbi_set_flip_vertically_on_load(false);
        if (embeddedTex->mHeight == 0) {
            data = stbi_load_from_memory(
                reinterpret_cast<const unsigned char*>(embeddedTex->pcData),
                embeddedTex->mWidth, &width, &height, &channels, 4
            );
        } else {
            width  = embeddedTex->mWidth;
            height = embeddedTex->mHeight;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, embeddedTex->pcData);
            glGenerateMipmap(GL_TEXTURE_2D);
            return texID;
        }

        if (data) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
            glGenerateMipmap(GL_TEXTURE_2D);
            stbi_image_free(data);
            return texID;
        }
        glDeleteTextures(1, &texID);
        return 0;
    }

    MaterialProps extractMaterial(aiMesh* mesh, const aiScene* scene) {
        MaterialProps matProps;
        if (mesh->mMaterialIndex >= 0) {
            aiMaterial* material = scene->mMaterials[mesh->mMaterialIndex];
            aiColor3D diffuse(0.85f, 0.85f, 0.88f);
            if (material->Get(AI_MATKEY_BASE_COLOR, diffuse) == AI_SUCCESS ||
                material->Get(AI_MATKEY_COLOR_DIFFUSE, diffuse) == AI_SUCCESS) {
                matProps.baseColor = glm::vec3(diffuse.r, diffuse.g, diffuse.b);
            }
            float metallic = 0.35f, roughness = 0.45f;
            if (material->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS) {
                matProps.metallic = std::clamp(metallic, 0.05f, 0.95f);
            }
            if (material->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS) {
                matProps.roughness = std::clamp(roughness, 0.08f, 0.95f);
            }

            unsigned int texID = loadMaterialTexture(scene, material, aiTextureType_BASE_COLOR);
            if (texID == 0) {
                texID = loadMaterialTexture(scene, material, aiTextureType_DIFFUSE);
            }
            if (texID != 0) {
                matProps.albedoMap    = texID;
                matProps.hasAlbedoMap = true;
            }
        }
        return matProps;
    }

    Mesh createWheelCylinderMesh(const glm::vec3& center, float radius, float width, const glm::vec3& color) {
        std::vector<Vertex> v;
        std::vector<unsigned int> ind;
        int segments = 32;
        float halfW  = width * 0.5f;
        for (int i = 0; i <= segments; ++i) {
            float theta = (float)i / segments * 2.0f * 3.14159265f;
            float cy = std::cos(theta);
            float cz = std::sin(theta);
            float cleat = (i % 2 == 0) ? 1.04f : 0.98f;
            glm::vec3 n(0.0f, cy, cz);
            for (int side = -1; side <= 1; side += 2) {
                Vertex vert;
                vert.Position  = center + glm::vec3(side * halfW, cy * radius * cleat, cz * radius * cleat);
                vert.Normal    = n;
                vert.TexCoords = glm::vec2((float)i / segments, side > 0 ? 1.0f : 0.0f);
                v.push_back(vert);
            }
        }
        for (int i = 0; i < segments; ++i) {
            unsigned int b = i * 2;
            ind.insert(ind.end(), {b, b+1, b+3, b, b+3, b+2});
        }
        MaterialProps mp;
        mp.baseColor = color;
        mp.metallic  = 0.75f;
        mp.roughness = 0.35f;
        return Mesh(v, ind, mp);
    }

    void buildProceduralPerseveranceFallback() {
        articulatedParts.clear();
        for (int w = 0; w < 6; ++w) {
            Mesh wheelMesh = createWheelCylinderMesh(wheelCentersModelSpace[w], 0.26f, 0.22f, glm::vec3(0.22f, 0.23f, 0.25f));
            articulatedParts.push_back({std::move(wheelMesh), PART_WHEEL, w});
            wheelSpecs[w].axleCenter = wheelCentersModelSpace[w];
            wheelSpecs[w].radius     = 0.26f;
            wheelSpecs[w].bottomY    = wheelCentersModelSpace[w].y - 0.26f;
            wheelSpecs[w].valid      = true;
            wheelDetected[w]         = true;
        }
        groundClearanceOffset = 0.0f;
        detectedWheelRadius   = 0.26f;
    }
};