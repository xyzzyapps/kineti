// kineti-import: Offline asset pipeline converting glTF 2.0 (via Assimp) into:
//   - <base>_skeleton.ozz : ozz runtime Skeleton
//   - <base>_anim_<i>.ozz : ozz runtime Animation clips
//   - <base>_rig.json     : auto-generated colliders + SwingTwist ragdoll joints
//   - <skin>.kskin        : weighted skin mesh (joint names, inverseBind, texture)
//
// Usage:
//   kineti-import <input.gltf> <out_dir> <base_name> [--skin-only] [--skin-name <name>] [--verify]

#include "kskin.h"

#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/texture.h>

#include <nlohmann/json.hpp>

#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/maths/transform.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace {

ozz::math::Transform decomposeAiMatrix(const aiMatrix4x4& m) {
    aiVector3D scaling, position;
    aiQuaternion rotation;
    m.Decompose(scaling, rotation, position);
    rotation.Normalize();
    ozz::math::Transform t;
    t.translation = ozz::math::Float3(position.x, position.y, position.z);
    t.rotation = ozz::math::Quaternion(rotation.x, rotation.y, rotation.z, rotation.w);
    t.scale = ozz::math::Float3(scaling.x, scaling.y, scaling.z);
    return t;
}

void aiMatToColMajor(const aiMatrix4x4& m, float out[16]) {
    out[0]  = m.a1; out[1]  = m.b1; out[2]  = m.c1; out[3]  = m.d1;
    out[4]  = m.a2; out[5]  = m.b2; out[6]  = m.c2; out[7]  = m.d2;
    out[8]  = m.a3; out[9]  = m.b3; out[10] = m.c3; out[11] = m.d3;
    out[12] = m.a4; out[13] = m.b4; out[14] = m.c4; out[15] = m.d4;
}

void ozzMatToColMajor(const ozz::math::Float4x4& m, float out[16]) {
    for (int c = 0; c < 4; ++c) {
        ozz::math::StorePtrU(m.cols[c], out + c * 4);
    }
}

void mulMat4Col(const float a[16], const float b[16], float out[16]) {
    float r[16];
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r[c * 4 + row] = a[0 * 4 + row] * b[c * 4 + 0] +
                             a[1 * 4 + row] * b[c * 4 + 1] +
                             a[2 * 4 + row] * b[c * 4 + 2] +
                             a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
    std::memcpy(out, r, sizeof(r));
}

bool invertMat4Col(const float m[16], float out[16]) {
    aiMatrix4x4 am(
        m[0], m[4], m[8],  m[12],
        m[1], m[5], m[9],  m[13],
        m[2], m[6], m[10], m[14],
        m[3], m[7], m[11], m[15]);
    float det = am.Determinant();
    if (std::fabs(det) < 1e-12f) return false;
    am.Inverse();
    aiMatToColMajor(am, out);
    return true;
}

void transformPoint(const float m[16], const float p[3], float out[3]) {
    out[0] = m[0] * p[0] + m[4] * p[1] + m[8]  * p[2] + m[12];
    out[1] = m[1] * p[0] + m[5] * p[1] + m[9]  * p[2] + m[13];
    out[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}

struct NodeInfo {
    const aiNode* node = nullptr;
    const aiNode* parent = nullptr;
    aiMatrix4x4 globalTransform;
    std::string canonicalName;
};

void collectNodes(const aiNode* node, const aiNode* parent, const aiMatrix4x4& parentGlobal,
                  std::vector<NodeInfo>& list,
                  std::unordered_map<const aiNode*, size_t>& nodeToIdx,
                  std::unordered_map<std::string, const aiNode*>& nameToNode) {
    NodeInfo info;
    info.node = node;
    info.parent = parent;
    info.globalTransform = parentGlobal * node->mTransformation;

    std::string rawName = node->mName.C_Str();
    if (rawName.empty() || nameToNode.count(rawName)) {
        info.canonicalName = "joint_" + std::to_string(list.size());
    } else {
        info.canonicalName = rawName;
    }

    size_t idx = list.size();
    list.push_back(info);
    nodeToIdx[node] = idx;
    nameToNode[info.canonicalName] = node;
    if (!rawName.empty()) {
        nameToNode.emplace(rawName, node);
    }

    for (unsigned int i = 0; i < node->mNumChildren; ++i) {
        collectNodes(node->mChildren[i], node, info.globalTransform, list, nodeToIdx, nameToNode);
    }
}

const aiNode* findMeshNode(const aiNode* node, unsigned int meshIndex) {
    for (unsigned int i = 0; i < node->mNumMeshes; ++i) {
        if (node->mMeshes[i] == meshIndex) return node;
    }
    for (unsigned int i = 0; i < node->mNumChildren; ++i) {
        if (const aiNode* r = findMeshNode(node->mChildren[i], meshIndex)) return r;
    }
    return nullptr;
}

float matrixMatchError(const aiMatrix4x4& a, const aiMatrix4x4& b) {
    const float* pa = &a.a1;
    const float* pb = &b.a1;
    float err = 0.0f;
    for (int i = 0; i < 16; ++i) err += std::fabs(pa[i] - pb[i]);
    return err;
}

const aiNode* resolveBoneNode(
    const aiBone* bone,
    const aiMatrix4x4& meshGlobal,
    const std::vector<NodeInfo>& nodes,
    const std::unordered_map<std::string, const aiNode*>& nameToNode,
    const std::set<const aiNode*>& alreadyMatched) {

    std::string bname = bone->mName.C_Str();
    auto it = nameToNode.find(bname);
    if (it != nameToNode.end()) return it->second;

    const aiNode* bestNode = nullptr;
    float bestErr = 1e9f;
    for (const auto& ni : nodes) {
        if (alreadyMatched.count(ni.node)) continue;
        aiMatrix4x4 prod = ni.globalTransform * bone->mOffsetMatrix;
        float eMesh = matrixMatchError(prod, meshGlobal);
        float eId = matrixMatchError(prod, aiMatrix4x4());
        float e = std::min(eMesh, eId);
        if (e < bestErr) {
            bestErr = e;
            bestNode = ni.node;
        }
    }
    if (bestNode && bestErr < 0.05f) {
        return bestNode;
    }
    return nullptr;
}

bool buildOzzJointSubtree(
    const aiNode* node,
    const std::set<const aiNode*>& includedNodes,
    const std::unordered_map<const aiNode*, size_t>& nodeToIdx,
    const std::vector<NodeInfo>& nodes,
    ozz::animation::offline::RawSkeleton::Joint& outJoint) {

    if (!includedNodes.count(node)) return false;
    const NodeInfo& ni = nodes.at(nodeToIdx.at(node));
    outJoint.name = ni.canonicalName.c_str();
    outJoint.transform = decomposeAiMatrix(node->mTransformation);

    for (unsigned int i = 0; i < node->mNumChildren; ++i) {
        if (!includedNodes.count(node->mChildren[i])) continue;
        ozz::animation::offline::RawSkeleton::Joint child;
        if (buildOzzJointSubtree(node->mChildren[i], includedNodes, nodeToIdx, nodes, child)) {
            outJoint.children.push_back(std::move(child));
        }
    }
    return true;
}

bool verifyOutputs(const std::string& skelPath,
                   const std::string& animPath,
                   const std::string& skinPath,
                   bool hasAnim) {
    ozz::animation::Skeleton skel;
    {
        ozz::io::File file(skelPath.c_str(), "rb");
        if (!file.opened()) { std::fprintf(stderr, "[verify] cannot open %s\n", skelPath.c_str()); return false; }
        ozz::io::IArchive archive(&file);
        if (!archive.TestTag<ozz::animation::Skeleton>()) {
            std::fprintf(stderr, "[verify] invalid skeleton tag in %s\n", skelPath.c_str());
            return false;
        }
        archive >> skel;
    }

    kskin::Data skin;
    if (!kskin::read(skinPath, skin)) {
        std::fprintf(stderr, "[verify] cannot read %s\n", skinPath.c_str());
        return false;
    }

    std::unordered_map<std::string, int> ozzMap;
    for (int j = 0; j < skel.num_joints(); ++j) {
        ozzMap[skel.joint_names()[j]] = j;
    }
    std::vector<int> skinToOzz(skin.jointNames.size(), -1);
    for (size_t k = 0; k < skin.jointNames.size(); ++k) {
        auto it = ozzMap.find(skin.jointNames[k]);
        if (it == ozzMap.end()) {
            std::fprintf(stderr, "[verify] skin joint '%s' not found in skeleton!\n", skin.jointNames[k].c_str());
            return false;
        }
        skinToOzz[k] = it->second;
    }

    ozz::animation::Animation anim;
    if (hasAnim) {
        ozz::io::File file(animPath.c_str(), "rb");
        if (!file.opened()) { std::fprintf(stderr, "[verify] cannot open %s\n", animPath.c_str()); return false; }
        ozz::io::IArchive archive(&file);
        if (!archive.TestTag<ozz::animation::Animation>()) {
            std::fprintf(stderr, "[verify] invalid animation tag in %s\n", animPath.c_str());
            return false;
        }
        archive >> anim;
    }

    auto evalSkinAt = [&](float ratio, std::vector<float>& outPos, float& minY, float& maxY) -> bool {
        std::vector<ozz::math::SoaTransform> locals(skel.num_soa_joints());
        for (int i = 0; i < skel.num_soa_joints(); ++i) {
            locals[i] = skel.joint_rest_poses()[i];
        }
        if (hasAnim) {
            ozz::animation::SamplingJob::Context ctx(skel.num_joints());
            ozz::animation::SamplingJob samp;
            samp.animation = &anim;
            samp.context = &ctx;
            samp.ratio = ratio;
            samp.output = ozz::make_span(locals);
            if (!samp.Run()) return false;
        }

        std::vector<ozz::math::Float4x4> models(skel.num_joints());
        ozz::animation::LocalToModelJob ltm;
        ltm.skeleton = &skel;
        ltm.input = ozz::make_span(locals);
        ltm.output = ozz::make_span(models);
        if (!ltm.Run()) return false;

        std::vector<float> skinMats(skin.jointNames.size() * 16);
        for (size_t k = 0; k < skin.jointNames.size(); ++k) {
            float mj[16];
            ozzMatToColMajor(models[skinToOzz[k]], mj);
            mulMat4Col(mj, &skin.inverseBind[k * 16], &skinMats[k * 16]);
        }

        minY = 1e9f; maxY = -1e9f;
        outPos.resize(skin.vertices.size() * 3);
        for (size_t vi = 0; vi < skin.vertices.size(); ++vi) {
            const auto& v = skin.vertices[vi];
            float p[3] = {0, 0, 0};
            for (int k = 0; k < 4; ++k) {
                if (v.weights[k] <= 0.0f) continue;
                float tp[3];
                transformPoint(&skinMats[v.joints[k] * 16], v.pos, tp);
                p[0] += v.weights[k] * tp[0];
                p[1] += v.weights[k] * tp[1];
                p[2] += v.weights[k] * tp[2];
            }
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                std::fprintf(stderr, "[verify] NaN/Inf skinned vertex %zu!\n", vi);
                return false;
            }
            outPos[vi * 3 + 0] = p[0];
            outPos[vi * 3 + 1] = p[1];
            outPos[vi * 3 + 2] = p[2];
            minY = std::min(minY, p[1]);
            maxY = std::max(maxY, p[1]);
        }
        return true;
    };

    std::vector<float> p0, p5;
    float minY0 = 0, maxY0 = 0, minY5 = 0, maxY5 = 0;
    if (!evalSkinAt(0.0f, p0, minY0, maxY0)) return false;
    if (!evalSkinAt(0.5f, p5, minY5, maxY5)) return false;

    float height = maxY0 - minY0;
    std::printf("[verify] t=0.0 Y=[%.3f, %.3f] height=%.3f m  joints=%d/%zu  verts=%zu\n",
                minY0, maxY0, height, skel.num_joints(), skin.jointNames.size(), skin.vertices.size());
    if (height < 1.0f || height > 2.5f) {
        std::fprintf(stderr, "[verify] unexpected standing height %.3f m!\n", height);
        return false;
    }

    if (hasAnim) {
        float maxDelta = 0.0f;
        for (size_t i = 0; i < p0.size(); ++i) {
            maxDelta = std::max(maxDelta, std::fabs(p5[i] - p0[i]));
        }
        std::printf("[verify] t=0.5 max vertex displacement vs t=0.0: %.4f m\n", maxDelta);
        if (maxDelta < 0.01f) {
            std::fprintf(stderr, "[verify] animation produced negligible movement!\n");
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[]) {
    if (argc < 4) {
        std::fprintf(stderr,
            "Usage: kineti-import <input.gltf> <out_dir> <base_name> [--skin-only] [--skin-name <name>] [--verify]\n");
        return 1;
    }

    std::string inputPath = argv[1];
    std::string outDir = argv[2];
    std::string baseName = argv[3];
    std::string skinName = baseName;
    bool skinOnly = false;
    bool verify = false;

    for (int i = 4; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--skin-only") skinOnly = true;
        else if (a == "--verify") verify = true;
        else if (a == "--skin-name" && i + 1 < argc) skinName = argv[++i];
    }

    fs::create_directories(outDir);

    Assimp::Importer importer;
    const unsigned int flags =
        aiProcess_Triangulate |
        aiProcess_LimitBoneWeights |
        aiProcess_GenSmoothNormals;
    const aiScene* scene = importer.ReadFile(inputPath, flags);
    if (!scene || !scene->mRootNode || scene->mNumMeshes == 0) {
        std::fprintf(stderr, "Assimp error loading '%s': %s\n",
                     inputPath.c_str(), importer.GetErrorString());
        return 1;
    }

    std::vector<NodeInfo> nodes;
    std::unordered_map<const aiNode*, size_t> nodeToIdx;
    std::unordered_map<std::string, const aiNode*> nameToNode;
    collectNodes(scene->mRootNode, nullptr, aiMatrix4x4(), nodes, nodeToIdx, nameToNode);

    std::unordered_map<const aiBone*, std::string> boneToCanonical;
    std::set<const aiNode*> boneNodes;

    for (unsigned int mi = 0; mi < scene->mNumMeshes; ++mi) {
        const aiMesh* mesh = scene->mMeshes[mi];
        if (mesh->mNumBones == 0) continue;
        const aiNode* meshNode = findMeshNode(scene->mRootNode, mi);
        aiMatrix4x4 meshGlobal = meshNode ? nodes[nodeToIdx[meshNode]].globalTransform : aiMatrix4x4();
        std::set<const aiNode*> matchedInMesh;

        for (unsigned int bi = 0; bi < mesh->mNumBones; ++bi) {
            const aiBone* bone = mesh->mBones[bi];
            const aiNode* bn = resolveBoneNode(bone, meshGlobal, nodes, nameToNode, matchedInMesh);
            if (!bn) {
                std::fprintf(stderr, "Failed to match bone '%s' (mesh %u) to any scene node!\n",
                             bone->mName.C_Str(), mi);
                return 1;
            }
            matchedInMesh.insert(bn);
            boneNodes.insert(bn);
            boneToCanonical[bone] = nodes[nodeToIdx[bn]].canonicalName;
        }
    }

    if (boneNodes.empty()) {
        std::fprintf(stderr, "No skinned bones found in '%s'\n", inputPath.c_str());
        return 1;
    }

    std::set<const aiNode*> includedNodes;
    for (const aiNode* bn : boneNodes) {
        for (const aiNode* cur = bn; cur != nullptr; cur = cur->mParent) {
            includedNodes.insert(cur);
        }
    }

    kskin::Data skin;
    std::unordered_map<std::string, uint16_t> skinJointIndex;

    auto getOrAddSkinJoint = [&](const std::string& name, const float invBind[16]) -> uint16_t {
        auto it = skinJointIndex.find(name);
        if (it != skinJointIndex.end()) return it->second;
        uint16_t idx = (uint16_t)skin.jointNames.size();
        skinJointIndex[name] = idx;
        skin.jointNames.push_back(name);
        skin.inverseBind.insert(skin.inverseBind.end(), invBind, invBind + 16);
        return idx;
    };

    bool gotMaterial = false;
    for (unsigned int mi = 0; mi < scene->mNumMeshes; ++mi) {
        const aiMesh* mesh = scene->mMeshes[mi];
        if (mesh->mNumBones == 0) continue;

        if (!gotMaterial && mesh->mMaterialIndex < scene->mNumMaterials) {
            gotMaterial = true;
            const aiMaterial* mat = scene->mMaterials[mesh->mMaterialIndex];
            aiColor4D col(1, 1, 1, 1);
            if (mat->Get(AI_MATKEY_BASE_COLOR, col) != AI_SUCCESS) {
                mat->Get(AI_MATKEY_COLOR_DIFFUSE, col);
            }
            skin.baseColor[0] = col.r;
            skin.baseColor[1] = col.g;
            skin.baseColor[2] = col.b;
            skin.baseColor[3] = col.a;

            aiString texPath;
            if (mat->GetTexture(aiTextureType_BASE_COLOR, 0, &texPath) == AI_SUCCESS ||
                mat->GetTexture(aiTextureType_DIFFUSE, 0, &texPath) == AI_SUCCESS) {
                const aiTexture* emb = scene->GetEmbeddedTexture(texPath.C_Str());
                if (emb && emb->mHeight == 0 && emb->mWidth > 0) {
                    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(emb->pcData);
                    skin.image.assign(ptr, ptr + emb->mWidth);
                }
            }
        }

        uint32_t baseVertex = (uint32_t)skin.vertices.size();
        skin.vertices.resize(baseVertex + mesh->mNumVertices);
        for (unsigned int vi = 0; vi < mesh->mNumVertices; ++vi) {
            auto& dst = skin.vertices[baseVertex + vi];
            dst.pos[0] = mesh->mVertices[vi].x;
            dst.pos[1] = mesh->mVertices[vi].y;
            dst.pos[2] = mesh->mVertices[vi].z;
            if (mesh->HasNormals()) {
                dst.nrm[0] = mesh->mNormals[vi].x;
                dst.nrm[1] = mesh->mNormals[vi].y;
                dst.nrm[2] = mesh->mNormals[vi].z;
            } else {
                dst.nrm[0] = 0; dst.nrm[1] = 1; dst.nrm[2] = 0;
            }
            if (mesh->HasTextureCoords(0)) {
                dst.uv[0] = mesh->mTextureCoords[0][vi].x;
                dst.uv[1] = mesh->mTextureCoords[0][vi].y;
            } else {
                dst.uv[0] = 0; dst.uv[1] = 0;
            }
            for (int k = 0; k < 4; ++k) {
                dst.joints[k] = 0;
                dst.weights[k] = 0.0f;
            }
        }

        for (unsigned int bi = 0; bi < mesh->mNumBones; ++bi) {
            const aiBone* bone = mesh->mBones[bi];
            const std::string& cname = boneToCanonical.at(bone);
            float ib[16];
            aiMatToColMajor(bone->mOffsetMatrix, ib);
            uint16_t jIdx = getOrAddSkinJoint(cname, ib);
            if (skin.jointNames.size() > kskin::kMaxJoints) {
                std::fprintf(stderr, "Exceeded kMaxJoints (%u)!\n", kskin::kMaxJoints);
                return 1;
            }
            for (unsigned int wi = 0; wi < bone->mNumWeights; ++wi) {
                unsigned int v = bone->mWeights[wi].mVertexId;
                float w = bone->mWeights[wi].mWeight;
                if (w <= 0.0f || v >= mesh->mNumVertices) continue;
                auto& dst = skin.vertices[baseVertex + v];
                int minSlot = 0;
                bool placed = false;
                for (int k = 0; k < 4; ++k) {
                    if (dst.weights[k] == 0.0f) {
                        dst.joints[k] = jIdx;
                        dst.weights[k] = w;
                        placed = true;
                        break;
                    }
                    if (dst.weights[k] < dst.weights[minSlot]) minSlot = k;
                }
                if (!placed && w > dst.weights[minSlot]) {
                    dst.joints[minSlot] = jIdx;
                    dst.weights[minSlot] = w;
                }
            }
        }

        for (unsigned int vi = 0; vi < mesh->mNumVertices; ++vi) {
            auto& dst = skin.vertices[baseVertex + vi];
            float sum = dst.weights[0] + dst.weights[1] + dst.weights[2] + dst.weights[3];
            if (sum > 1e-6f) {
                for (int k = 0; k < 4; ++k) dst.weights[k] /= sum;
            } else {
                dst.joints[0] = 0;
                dst.weights[0] = 1.0f;
            }
        }

        for (unsigned int fi = 0; fi < mesh->mNumFaces; ++fi) {
            const aiFace& f = mesh->mFaces[fi];
            if (f.mNumIndices != 3) continue;
            skin.indices.push_back(baseVertex + f.mIndices[0]);
            skin.indices.push_back(baseVertex + f.mIndices[1]);
            skin.indices.push_back(baseVertex + f.mIndices[2]);
        }
    }

    std::string skinOutPath = (fs::path(outDir) / (skinName + ".kskin")).string();
    if (!kskin::write(skinOutPath, skin)) {
        std::fprintf(stderr, "Failed to write %s\n", skinOutPath.c_str());
        return 1;
    }
    std::printf("Wrote skin: %s (%zu verts, %zu tris, %zu joints, %zu tex bytes)\n",
                skinOutPath.c_str(), skin.vertices.size(), skin.indices.size() / 3,
                skin.jointNames.size(), skin.image.size());

    if (skinOnly) {
        return 0;
    }

    ozz::animation::offline::RawSkeleton rawSkel;
    ozz::animation::offline::RawSkeleton::Joint rootJoint;
    if (!buildOzzJointSubtree(scene->mRootNode, includedNodes, nodeToIdx, nodes, rootJoint)) {
        std::fprintf(stderr, "Failed to build RawSkeleton subtree\n");
        return 1;
    }
    rawSkel.roots.push_back(std::move(rootJoint));
    if (!rawSkel.Validate()) {
        std::fprintf(stderr, "RawSkeleton validation failed!\n");
        return 1;
    }

    ozz::animation::offline::SkeletonBuilder skelBuilder;
    ozz::unique_ptr<ozz::animation::Skeleton> runtimeSkel = skelBuilder(rawSkel);
    if (!runtimeSkel) {
        std::fprintf(stderr, "SkeletonBuilder failed!\n");
        return 1;
    }

    std::string skelOutPath = (fs::path(outDir) / (baseName + "_skeleton.ozz")).string();
    {
        ozz::io::File file(skelOutPath.c_str(), "wb");
        if (!file.opened()) { std::fprintf(stderr, "Cannot open %s\n", skelOutPath.c_str()); return 1; }
        ozz::io::OArchive archive(&file);
        archive << *runtimeSkel;
    }
    std::printf("Wrote skeleton: %s (%d joints)\n", skelOutPath.c_str(), runtimeSkel->num_joints());

    std::unordered_map<std::string, int> ozzJointByName;
    for (int j = 0; j < runtimeSkel->num_joints(); ++j) {
        ozzJointByName[runtimeSkel->joint_names()[j]] = j;
    }

    // Collect rest-pose transform per ozz joint index so un-keyed channels preserve rest pose
    // (otherwise ozz AnimationBuilder defaults empty tracks to Identity, losing ancestor rotations like Z->Y!).
    std::vector<ozz::math::Transform> ozzRestLocal(runtimeSkel->num_joints(), ozz::math::Transform::identity());
    {
        std::function<void(const ozz::animation::offline::RawSkeleton::Joint&)> collectRest =
            [&](const ozz::animation::offline::RawSkeleton::Joint& jnt) {
                auto it = ozzJointByName.find(jnt.name.c_str());
                if (it != ozzJointByName.end()) ozzRestLocal[it->second] = jnt.transform;
                for (const auto& ch : jnt.children) collectRest(ch);
            };
        for (const auto& r : rawSkel.roots) collectRest(r);
    }

    std::string firstAnimPath;
    for (unsigned int ai = 0; ai < scene->mNumAnimations; ++ai) {
        const aiAnimation* anim = scene->mAnimations[ai];
        double tps = anim->mTicksPerSecond > 0.0 ? anim->mTicksPerSecond : 24.0;
        float duration = std::max((float)(anim->mDuration / tps), 1e-3f);

        ozz::animation::offline::RawAnimation rawAnim;
        rawAnim.name = (anim->mName.length > 0 ? anim->mName.C_Str() : ("anim_" + std::to_string(ai))).c_str();
        rawAnim.duration = duration;
        rawAnim.tracks.resize(runtimeSkel->num_joints());

        for (unsigned int ci = 0; ci < anim->mNumChannels; ++ci) {
            const aiNodeAnim* ch = anim->mChannels[ci];
            auto itN = nameToNode.find(ch->mNodeName.C_Str());
            if (itN == nameToNode.end()) continue;
            const std::string& cname = nodes[nodeToIdx[itN->second]].canonicalName;
            auto itJ = ozzJointByName.find(cname);
            if (itJ == ozzJointByName.end()) continue;

            auto& track = rawAnim.tracks[itJ->second];
            for (unsigned int k = 0; k < ch->mNumPositionKeys; ++k) {
                float t = std::clamp((float)(ch->mPositionKeys[k].mTime / tps), 0.0f, duration);
                if (!track.translations.empty() && t <= track.translations.back().time) continue;
                const auto& v = ch->mPositionKeys[k].mValue;
                track.translations.push_back({t, ozz::math::Float3(v.x, v.y, v.z)});
            }
            for (unsigned int k = 0; k < ch->mNumRotationKeys; ++k) {
                float t = std::clamp((float)(ch->mRotationKeys[k].mTime / tps), 0.0f, duration);
                if (!track.rotations.empty() && t <= track.rotations.back().time) continue;
                aiQuaternion q = ch->mRotationKeys[k].mValue;
                q.Normalize();
                track.rotations.push_back({t, ozz::math::Quaternion(q.x, q.y, q.z, q.w)});
            }
            for (unsigned int k = 0; k < ch->mNumScalingKeys; ++k) {
                float t = std::clamp((float)(ch->mScalingKeys[k].mTime / tps), 0.0f, duration);
                if (!track.scales.empty() && t <= track.scales.back().time) continue;
                const auto& v = ch->mScalingKeys[k].mValue;
                track.scales.push_back({t, ozz::math::Float3(v.x, v.y, v.z)});
            }
        }

        // Fill any empty translation/rotation/scale track from joint rest pose
        for (int j = 0; j < runtimeSkel->num_joints(); ++j) {
            auto& track = rawAnim.tracks[j];
            if (track.translations.empty()) {
                track.translations.push_back({0.0f, ozzRestLocal[j].translation});
            }
            if (track.rotations.empty()) {
                track.rotations.push_back({0.0f, ozzRestLocal[j].rotation});
            }
            if (track.scales.empty()) {
                track.scales.push_back({0.0f, ozzRestLocal[j].scale});
            }
        }

        if (!rawAnim.Validate()) {
            std::fprintf(stderr, "RawAnimation %u validation failed!\n", ai);
            return 1;
        }

        ozz::animation::offline::AnimationBuilder animBuilder;
        ozz::unique_ptr<ozz::animation::Animation> runtimeAnim = animBuilder(rawAnim);
        if (!runtimeAnim) {
            std::fprintf(stderr, "AnimationBuilder failed for clip %u\n", ai);
            return 1;
        }

        std::string animOutPath = (fs::path(outDir) / (baseName + "_anim_" + std::to_string(ai) + ".ozz")).string();
        if (ai == 0) firstAnimPath = animOutPath;
        ozz::io::File file(animOutPath.c_str(), "wb");
        if (!file.opened()) { std::fprintf(stderr, "Cannot open %s\n", animOutPath.c_str()); return 1; }
        ozz::io::OArchive archive(&file);
        archive << *runtimeAnim;
        std::printf("Wrote animation %u: %s (duration=%.2fs, %d tracks)\n",
                    ai, animOutPath.c_str(), runtimeAnim->duration(), runtimeAnim->num_tracks());
    }

    {
        std::vector<ozz::math::Float4x4> restModels(runtimeSkel->num_joints());
        ozz::animation::LocalToModelJob ltm;
        ltm.skeleton = runtimeSkel.get();
        ltm.input = runtimeSkel->joint_rest_poses();
        ltm.output = ozz::make_span(restModels);
        if (!ltm.Run()) {
            std::fprintf(stderr, "Rest pose LocalToModelJob failed!\n");
            return 1;
        }

        std::vector<std::array<float, 16>> ozzModelMats(runtimeSkel->num_joints());
        std::vector<std::array<float, 16>> ozzInvModelMats(runtimeSkel->num_joints());
        for (int j = 0; j < runtimeSkel->num_joints(); ++j) {
            ozzMatToColMajor(restModels[j], ozzModelMats[j].data());
            invertMat4Col(ozzModelMats[j].data(), ozzInvModelMats[j].data());
        }

        std::vector<int> skinToOzz(skin.jointNames.size(), -1);
        std::vector<std::array<float, 16>> restSkinMats(skin.jointNames.size());
        for (size_t k = 0; k < skin.jointNames.size(); ++k) {
            skinToOzz[k] = ozzJointByName.at(skin.jointNames[k]);
            mulMat4Col(ozzModelMats[skinToOzz[k]].data(), &skin.inverseBind[k * 16], restSkinMats[k].data());
        }

        struct JointBounds {
            bool valid = false;
            float minP[3] = {1e9f, 1e9f, 1e9f};
            float maxP[3] = {-1e9f, -1e9f, -1e9f};
            int count = 0;
        };
        std::vector<JointBounds> bounds(runtimeSkel->num_joints());

        for (const auto& v : skin.vertices) {
            float worldP[3] = {0, 0, 0};
            int domSkin = v.joints[0];
            float domW = v.weights[0];
            for (int k = 0; k < 4; ++k) {
                if (v.weights[k] > domW) { domW = v.weights[k]; domSkin = v.joints[k]; }
                if (v.weights[k] <= 0.0f) continue;
                float tp[3];
                transformPoint(restSkinMats[v.joints[k]].data(), v.pos, tp);
                worldP[0] += v.weights[k] * tp[0];
                worldP[1] += v.weights[k] * tp[1];
                worldP[2] += v.weights[k] * tp[2];
            }
            if (domW < 0.25f) continue;
            int jIdx = skinToOzz[domSkin];
            float localP[3];
            transformPoint(ozzInvModelMats[jIdx].data(), worldP, localP);
            auto& b = bounds[jIdx];
            b.valid = true;
            b.count++;
            for (int a = 0; a < 3; ++a) {
                b.minP[a] = std::min(b.minP[a], localP[a]);
                b.maxP[a] = std::max(b.maxP[a], localP[a]);
            }
        }

        int headJoint = -1;
        float bestY = -1e9f;
        for (int j = 0; j < runtimeSkel->num_joints(); ++j) {
            if (!bounds[j].valid) continue;
            float wy = ozzModelMats[j][13];
            if (wy > bestY) { bestY = wy; headJoint = j; }
        }

        nlohmann::json rigJson;
        rigJson["skeleton"] = baseName + "_skeleton.ozz";
        rigJson["walkAnim"] = baseName + "_anim_0.ozz";
        rigJson["colliders"] = nlohmann::json::array();
        rigJson["joints"] = nlohmann::json::array();

        std::vector<bool> hasCollider(runtimeSkel->num_joints(), false);
        for (int j = 0; j < runtimeSkel->num_joints(); ++j) {
            if (!bounds[j].valid) continue;
            const auto& b = bounds[j];
            float cx = 0.5f * (b.minP[0] + b.maxP[0]);
            float cy = 0.5f * (b.minP[1] + b.maxP[1]);
            float cz = 0.5f * (b.minP[2] + b.maxP[2]);
            float hx = std::max(0.045f, 0.5f * (b.maxP[0] - b.minP[0]));
            float hy = std::max(0.045f, 0.5f * (b.maxP[1] - b.minP[1]));
            float hz = std::max(0.045f, 0.5f * (b.maxP[2] - b.minP[2]));
            float vol = 8.0f * hx * hy * hz;
            float mass = std::clamp(vol * 120.0f, 2.0f, 22.0f);

            std::string shape = (j == headJoint) ? "sphere" : "box";
            float hitMult = (j == headJoint) ? 2.5f : (mass > 10.0f ? 1.0f : 0.8f);

            nlohmann::json c;
            c["joint"] = runtimeSkel->joint_names()[j];
            c["shape"] = shape;
            c["offset"] = {cx, cy, cz};
            c["halfExtents"] = {hx, hy, hz};
            if (shape == "sphere") {
                c["radius"] = std::max({hx, hy, hz});
            }
            c["mass"] = mass;
            c["hitMultiplier"] = hitMult;
            c["isHead"] = (j == headJoint);
            rigJson["colliders"].push_back(c);
            hasCollider[j] = true;
        }

        const auto parents = runtimeSkel->joint_parents();
        for (int j = 0; j < runtimeSkel->num_joints(); ++j) {
            if (!hasCollider[j]) continue;
            int p = parents[j];
            while (p != ozz::animation::Skeleton::kNoParent && !hasCollider[p]) {
                p = parents[p];
            }
            if (p != ozz::animation::Skeleton::kNoParent) {
                nlohmann::json jt;
                jt["parent"] = runtimeSkel->joint_names()[p];
                jt["child"] = runtimeSkel->joint_names()[j];
                jt["swingDeg"] = 45.0f;
                jt["twistDeg"] = 30.0f;
                rigJson["joints"].push_back(jt);
            }
        }

        std::string rigOutPath = (fs::path(outDir) / (baseName + "_rig.json")).string();
        std::ofstream rf(rigOutPath);
        rf << rigJson.dump(2) << "\n";
        std::printf("Wrote rig: %s (%zu colliders, %zu joints, head='%s')\n",
                    rigOutPath.c_str(), rigJson["colliders"].size(), rigJson["joints"].size(),
                    headJoint >= 0 ? runtimeSkel->joint_names()[headJoint] : "none");
    }

    if (verify) {
        if (!verifyOutputs(skelOutPath, firstAnimPath, skinOutPath, !firstAnimPath.empty())) {
            return 1;
        }
        std::printf("[verify] PASSED\n");
    }

    return 0;
}
