#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <vector>
#include <cstddef>

struct Vertex {
    glm::vec3 Position;
    glm::vec3 Normal;
    glm::vec2 TexCoords;
    glm::vec3 Tangent;
};

struct MaterialProps {
    glm::vec3 baseColor = glm::vec3(0.85f, 0.85f, 0.88f);
    float metallic      = 0.35f;
    float roughness     = 0.45f;
    float ao            = 1.0f;
    unsigned int albedoMap = 0;
    bool hasAlbedoMap      = false;
};

class Mesh {
public:
    std::vector<Vertex>       vertices;
    std::vector<unsigned int> indices;
    MaterialProps             material;
    unsigned int              VAO = 0;

    // Local AABB for fast geometry inspection
    glm::vec3 aabbMin = glm::vec3( 1e9f);
    glm::vec3 aabbMax = glm::vec3(-1e9f);

    Mesh(std::vector<Vertex> vertices, std::vector<unsigned int> indices, MaterialProps mat)
        : vertices(std::move(vertices)), indices(std::move(indices)), material(mat) {
        computeBoundsAndTangents();
        setupMesh();
    }

    // Backwards-compatible constructor accepting a simple RGB baseColor
    Mesh(std::vector<Vertex> vertices, std::vector<unsigned int> indices, glm::vec3 color)
        : vertices(std::move(vertices)), indices(std::move(indices)) {
        this->material.baseColor = color;
        computeBoundsAndTangents();
        setupMesh();
    }

    void Draw(unsigned int shaderProgram) const {
        glUniform3fv(glGetUniformLocation(shaderProgram, "materialColor"), 1, glm::value_ptr(material.baseColor));
        glUniform1f(glGetUniformLocation(shaderProgram, "uMetallic"), material.metallic);
        glUniform1f(glGetUniformLocation(shaderProgram, "uRoughness"), material.roughness);
        glUniform1f(glGetUniformLocation(shaderProgram, "uAO"), material.ao);
        glUniform1i(glGetUniformLocation(shaderProgram, "uHasAlbedoMap"), material.hasAlbedoMap ? 1 : 0);

        if (material.hasAlbedoMap && material.albedoMap != 0) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, material.albedoMap);
            glUniform1i(glGetUniformLocation(shaderProgram, "uAlbedoMap"), 0);
        }

        glBindVertexArray(VAO);
        glDrawElements(GL_TRIANGLES, static_cast<unsigned int>(indices.size()), GL_UNSIGNED_INT, 0);
        glBindVertexArray(0);
    }

private:
    unsigned int VBO = 0, EBO = 0;

    void computeBoundsAndTangents() {
        aabbMin = glm::vec3( 1e9f);
        aabbMax = glm::vec3(-1e9f);
        for (auto& v : vertices) {
            aabbMin = glm::min(aabbMin, v.Position);
            aabbMax = glm::max(aabbMax, v.Position);
            v.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
        }

        // Compute per-triangle tangents for normal/anisotropic metallic shading
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            Vertex& v0 = vertices[indices[i]];
            Vertex& v1 = vertices[indices[i + 1]];
            Vertex& v2 = vertices[indices[i + 2]];

            glm::vec3 edge1 = v1.Position - v0.Position;
            glm::vec3 edge2 = v2.Position - v0.Position;
            glm::vec2 dUV1  = v1.TexCoords - v0.TexCoords;
            glm::vec2 dUV2  = v2.TexCoords - v0.TexCoords;

            float denom = (dUV1.x * dUV2.y - dUV2.x * dUV1.y);
            glm::vec3 tangent(1.0f, 0.0f, 0.0f);
            if ( std::abs(denom) > 1e-6f ) {
                float f = 1.0f / denom;
                tangent = f * (dUV2.y * edge1 - dUV1.y * edge2);
            } else if (glm::length(edge1) > 1e-6f) {
                tangent = glm::normalize(edge1);
            }
            v0.Tangent += tangent;
            v1.Tangent += tangent;
            v2.Tangent += tangent;
        }

        for (auto& v : vertices) {
            if (glm::length(v.Tangent) > 1e-6f) {
                v.Tangent = glm::normalize(v.Tangent);
            } else {
                v.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
            }
        }
    }

    void setupMesh() {
        glGenVertexArrays(1, &VAO);
        glGenBuffers(1, &VBO);
        glGenBuffers(1, &EBO);

        glBindVertexArray(VAO);
        glBindBuffer(GL_ARRAY_BUFFER, VBO);
        glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(unsigned int), indices.data(), GL_STATIC_DRAW);

        // Location 0: Position
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);
        // Location 1: TexCoords
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, TexCoords));
        // Location 2: Normal
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, Normal));
        // Location 3: Tangent
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, Tangent));

        glBindVertexArray(0);
    }
};