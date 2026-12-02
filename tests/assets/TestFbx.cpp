// FBX import (ADR 0070): the generated fixtures of tests/data/fbx (see generate.py) against their glTF
// counterparts, skins and weights, rig maps of Mixamo and Unreal names, errors on truncated and mutated
// files, and the cooker.

#include "AssetTestProject.hpp"

#include <illusion/assets/AssetCooker.hpp>
#include <illusion/assets/AssetDatabase.hpp>
#include <illusion/assets/ImportSettings.hpp>
#include <illusion/assets/Model.hpp>
#include <illusion/assets/Rig.hpp>
#include <illusion/platform/Archive.hpp>
#include <illusion/platform/FileSystem.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;

namespace
{

constexpr f32 kTolerance = 1e-4f;

void mountTestData(VirtualFileSystem& files)
{
    REQUIRE(files.mount("test", utf8Path(ILLUSION_TEST_DATA_DIR)) == FileError::None);
}

ModelData load(std::string_view path, std::vector<std::string>* dependencies = nullptr)
{
    VirtualFileSystem files;
    mountTestData(files);
    std::string error;
    std::optional<ModelData> model = loadModelFile(files, path, &error, dependencies);
    INFO(error);
    REQUIRE(model.has_value());
    return std::move(*model);
}

bool near(Vec3 a, Vec3 b, f32 tolerance = kTolerance)
{
    return glm::length(a - b) <= tolerance;
}

// Model-space matrices of the rest pose of @p skeleton.
std::vector<Mat4> restPose(const Skeleton& skeleton)
{
    std::vector<Mat4> model(skeleton.joints.size());
    for (usize j = 0; j < skeleton.joints.size(); ++j)
    {
        const SkeletonJoint& joint = skeleton.joints[j];
        const Mat4 local = glm::translate(Mat4(1.0f), joint.translation) * glm::mat4_cast(joint.rotation) *
                           glm::scale(Mat4(1.0f), joint.scale);
        model[j] =
            (joint.parent >= 0 ? model[static_cast<usize>(joint.parent)] : skeleton.rootTransform) * local;
    }
    return model;
}

i32 jointNamed(const Skeleton& skeleton, std::string_view name)
{
    for (usize j = 0; j < skeleton.joints.size(); ++j)
    {
        if (skeleton.joints[j].name == name)
        {
            return static_cast<i32>(j);
        }
    }
    return -1;
}

const Vertex* vertexAt(const MeshData& mesh, Vec3 position, usize* index = nullptr)
{
    for (usize v = 0; v < mesh.vertices.size(); ++v)
    {
        if (near(mesh.vertices[v].position, position))
        {
            if (index != nullptr)
            {
                *index = v;
            }
            return &mesh.vertices[v];
        }
    }
    return nullptr;
}

// @p name without an exporter's numeric suffix ("mixamorig:Hips_01" -> "mixamorig:Hips").
std::string withoutSuffix(const std::string& name)
{
    const usize underscore = name.rfind('_');
    const bool numbered = underscore != std::string::npos && underscore + 1 < name.size() &&
                          std::all_of(name.begin() + static_cast<std::ptrdiff_t>(underscore + 1), name.end(),
                                      [](char c) { return c >= '0' && c <= '9'; });
    return numbered ? name.substr(0, underscore) : name;
}

// Every joint of @p fbx sits where the joint of @p gltf with its name (without @p suffixed numbers) sits,
// both in their rest poses, with the same parent and bone.
void checkSameRig(const Skeleton& fbx, const Skeleton& gltf, bool suffixed)
{
    REQUIRE(fbx.joints.size() == gltf.joints.size());
    const std::vector<Mat4> fbxModel = restPose(fbx);
    const std::vector<Mat4> gltfModel = restPose(gltf);
    const auto nameOf = [&](const std::string& name) {
        return suffixed ? withoutSuffix(name) : name;
    };
    for (usize j = 0; j < fbx.joints.size(); ++j)
    {
        const SkeletonJoint& joint = fbx.joints[j];
        INFO(joint.name);
        const i32 other = jointNamed(gltf, nameOf(joint.name));
        REQUIRE(other >= 0);
        const auto g = static_cast<usize>(other);
        const i32 parent = gltf.joints[g].parent;
        CHECK(
            (joint.parent < 0 ? std::string() : nameOf(fbx.joints[static_cast<usize>(joint.parent)].name)) ==
            (parent < 0 ? std::string() : gltf.joints[static_cast<usize>(parent)].name));
        CHECK(fbx.rig.bones[j] == gltf.rig.bones[g]);
        CHECK(near(Vec3(fbxModel[j][3]), Vec3(gltfModel[g][3])));
        for (glm::length_t axis = 0; axis < 3; ++axis)
        {
            CHECK(near(glm::normalize(Vec3(fbxModel[j][axis])), glm::normalize(Vec3(gltfModel[g][axis]))));
        }
        // Rest equals bind: skinning the rest pose moves nothing.
        const Mat4 skin = fbxModel[j] * joint.inverseBind;
        for (glm::length_t c = 0; c < 4; ++c)
        {
            CHECK(glm::length(Vec4(skin[c]) - Mat4(1.0f)[c]) < 1e-3f);
        }
    }
}

usize mappedBones(const RigMap& rig)
{
    return static_cast<usize>(
        std::count_if(rig.bones.begin(), rig.bones.end(), [](const std::string& b) { return !b.empty(); }));
}

} // namespace

TEST_CASE("an FBX quad in centimetres with z up imports like the glTF quad")
{
    std::vector<std::string> dependencies;
    const ModelData fbx = load("test:/fbx/quad.fbx", &dependencies);
    const ModelData gltf = load("test:/gltf/scene/two_nodes.gltf");
    CHECK(dependencies.front() == "test:/fbx/quad.fbx");
    CHECK(std::find(dependencies.begin(), dependencies.end(), "test:/gltf/textures/checker.png") !=
          dependencies.end());

    REQUIRE(fbx.meshes.size() == 1);
    const MeshData& mesh = fbx.meshes[0];
    CHECK(mesh.vertices.size() == 4);
    CHECK(mesh.indices.size() == 6);
    REQUIRE(mesh.submeshes.size() == 1);
    CHECK(mesh.submeshes[0].material == 0);
    CHECK(mesh.skin.empty());

    // Same world positions, normals and texture coordinates; the vertices pair up by UV.
    REQUIRE(fbx.nodes.size() == 2);
    CHECK(fbx.nodes[0].name == "root");
    CHECK(fbx.nodes[1].name == "child");
    CHECK(fbx.nodes[1].parent == 0);
    CHECK(fbx.nodes[1].mesh == 0);
    const Mat4 fbxWorld = fbx.worldMatrices()[1];
    const Mat4 gltfWorld = gltf.worldMatrices()[1];
    CHECK(near(Vec3(fbxWorld[3]), Vec3(1, 2, 3)));
    for (const Vertex& vertex : mesh.vertices)
    {
        const auto match = std::find_if(gltf.meshes[0].vertices.begin(), gltf.meshes[0].vertices.end(),
                                        [&](const Vertex& other) { return other.uv == vertex.uv; });
        REQUIRE(match != gltf.meshes[0].vertices.end());
        CHECK(near(Vec3(fbxWorld * Vec4(vertex.position, 1.0f)),
                   Vec3(gltfWorld * Vec4(match->position, 1.0f))));
        CHECK(near(glm::normalize(Mat3(fbxWorld) * vertex.normal),
                   glm::normalize(Mat3(gltfWorld) * match->normal)));
        CHECK(vertex.tangent.w == 0.0f);
    }
    CHECK(near(fbx.bounds().min, gltf.bounds().min));
    CHECK(near(fbx.bounds().max, gltf.bounds().max));

    // The Blender material: metalness from ReflectionFactor, roughness from Shininess.
    REQUIRE(fbx.materials.size() == 1);
    const MaterialData& material = fbx.materials[0];
    CHECK(material.name == "checker");
    CHECK(near(Vec3(material.baseColorFactor), Vec3(0.5f, 1.0f, 1.0f)));
    CHECK(material.baseColorFactor.w == doctest::Approx(1.0));
    CHECK(material.metallicFactor == doctest::Approx(0.25));
    CHECK(material.roughnessFactor == doctest::Approx(0.75));
    CHECK(near(material.emissiveFactor, Vec3(0.1f, 0.2f, 0.3f)));
    CHECK(material.alphaMode == AlphaMode::Opaque);
    REQUIRE(material.baseColorTexture.isSet());
    CHECK(material.baseColorTexture.wrapU == TextureWrap::ClampToEdge);
    CHECK(material.baseColorTexture.wrapV == TextureWrap::Repeat);
    CHECK_FALSE(material.normalTexture.isSet());
    CHECK_FALSE(material.metallicRoughnessTexture.isSet());

    REQUIRE(fbx.images.size() == 1);
    const Image& image = fbx.images[0];
    CHECK(image.format == ImageFormat::RGBA8Srgb);
    CHECK(image.width() == 2);
    CHECK(image.mips.size() == 2);
    CHECK(static_cast<u8>(image.mip(0)[0]) == 255); // red top-left, as in the glTF quad
    CHECK(static_cast<u8>(image.mip(0)[1]) == 0);
    CHECK(fbx.skins.empty());
    CHECK(fbx.animations.empty());
}

TEST_CASE("an FBX with an embedded texture, polygons and no normals imports one submesh per material")
{
    std::vector<std::string> dependencies;
    const ModelData model = load("test:/fbx/embedded.fbx", &dependencies);
    CHECK(dependencies == std::vector<std::string>{"test:/fbx/embedded.fbx"});
    REQUIRE(model.meshes.size() == 1);
    const MeshData& mesh = model.meshes[0];
    REQUIRE(mesh.submeshes.size() == 2);
    CHECK(mesh.submeshes[0].indexCount == 3); // the triangle
    CHECK(mesh.submeshes[0].material == 0);
    CHECK(mesh.submeshes[1].indexCount == 9); // the pentagon as three triangles
    CHECK(mesh.submeshes[1].material == 1);
    CHECK(mesh.vertices.size() == 8);
    for (const Vertex& vertex : mesh.vertices)
    {
        CHECK(near(vertex.normal, Vec3(0, 0, 1))); // generated
    }
    // Counter-clockwise triangles seen from +z, as in glTF.
    for (usize i = 0; i < mesh.indices.size(); i += 3)
    {
        const Vec3 a = mesh.vertices[mesh.indices[i]].position;
        const Vec3 b = mesh.vertices[mesh.indices[i + 1]].position;
        const Vec3 c = mesh.vertices[mesh.indices[i + 2]].position;
        CHECK(glm::cross(b - a, c - a).z > 0.0f);
    }
    // UVs flip to a top-left origin.
    const Vertex* corner = vertexAt(mesh, Vec3(2, 0, 0));
    REQUIRE(corner != nullptr);
    CHECK(near(Vec3(corner->uv, 0.0f), Vec3(0.5f, 1.0f, 0.0f)));

    REQUIRE(model.materials.size() == 2);
    const MaterialData& textured = model.materials[0];
    REQUIRE(textured.baseColorTexture.isSet());
    REQUIRE(model.images.size() == 1);
    CHECK(model.images[0].width() == 2);
    CHECK(static_cast<u8>(model.images[0].mip(0)[0]) == 255);
    const MaterialData& plain = model.materials[1];
    CHECK(near(Vec3(plain.baseColorFactor), Vec3(0.1f, 0.2f, 0.3f)));
    CHECK(plain.baseColorFactor.w == doctest::Approx(0.5));
    CHECK(plain.alphaMode == AlphaMode::Blend);
    CHECK(plain.metallicFactor == 0.0f);
    CHECK(plain.roughnessFactor == doctest::Approx(0.5)); // 1 - sqrt(25) / 10
}

TEST_CASE("a Mixamo FBX skin keeps its joint names, maps every humanoid bone and four weights per vertex")
{
    const ModelData fbx = load("test:/fbx/humanoid_mixamo.fbx");
    const ModelData gltf = load("test:/gltf/humanoid_a.gltf");
    REQUIRE(fbx.skins.size() == 1);
    const Skeleton& skeleton = fbx.skins[0];
    // The same rig in metres, its names with Mixamo's suffixes "_01", "_02", ...
    checkSameRig(skeleton, gltf.skins[0], true);
    CHECK(skeleton.joints[0].name == "mixamorig:Hips_01");

    RigMapReport report;
    const RigMap rig = generateRigMap(skeleton, &report);
    CHECK(rig == skeleton.rig);
    CHECK(report.humanoid);
    CHECK(report.warnings.empty());
    CHECK(mappedBones(rig) == 54);
    CHECK(rig.find("hips") == 0);

    REQUIRE(fbx.meshes.size() == 1);
    const MeshData& mesh = fbx.meshes[0];
    CHECK(mesh.skeleton == 0);
    REQUIRE(mesh.skin.size() == mesh.vertices.size());
    CHECK(mesh.jointBounds.size() == skeleton.joints.size());
    const auto skinAt = [&](Vec3 position) {
        usize index = 0;
        REQUIRE(vertexAt(mesh, position, &index) != nullptr);
        return mesh.skin[index];
    };
    const i32 hips = jointNamed(skeleton, "mixamorig:Hips_01");
    const i32 spine = jointNamed(skeleton, "mixamorig:Spine_02");
    const i32 spine1 = jointNamed(skeleton, "mixamorig:Spine1_03");
    const i32 neck = jointNamed(skeleton, "mixamorig:Neck_05");
    const i32 leftUpLeg = rig.find("leftUpperLeg");
    REQUIRE(leftUpLeg >= 0);
    for (const SkinVertex& vertex : mesh.skin)
    {
        CHECK(vertex.weights[0] + vertex.weights[1] + vertex.weights[2] + vertex.weights[3] == 65535);
    }
    // Five influences: the smallest is dropped, the rest normalised, equal weights by joint order.
    const SkinVertex five = skinAt(Vec3(0.1f, 1.05f, 0.0f));
    CHECK(five.joints == std::array<u16, 4>{static_cast<u16>(hips), static_cast<u16>(spine),
                                            static_cast<u16>(spine1), static_cast<u16>(neck)});
    CHECK(five.weights[0] == 23832); // 0.4 / 1.1, plus the rounding remainder
    CHECK(five.weights[1] == 17873);
    CHECK(five.weights[2] == 11915);
    CHECK(five.weights[3] == 11915);
    const SkinVertex half = skinAt(Vec3(0.1f, 0.95f, 0.0f));
    CHECK(half.weights[0] + half.weights[1] == 65535);
    CHECK(std::abs(i32{half.weights[0]} - i32{half.weights[1]}) <= 1);
    const SkinVertex heavy = skinAt(Vec3(-0.1f, 1.05f, 0.0f)); // a weight of 2
    CHECK(heavy.joints[0] == leftUpLeg);
    CHECK(heavy.weights[0] == 65535);
    const SkinVertex none = skinAt(Vec3(-0.12f, 1.25f, 0.0f));
    CHECK(none.joints[0] == 0);
    CHECK(none.weights[0] == 65535);
    CHECK(mesh.jointBounds[static_cast<usize>(spine)].isValid());

    REQUIRE(fbx.animations.size() == 2);
    CHECK(fbx.animations[0].name == "walk");
    CHECK(fbx.animations[0].skeleton == 0);
    CHECK(fbx.animations[0].duration == doctest::Approx(1.0));
    const AnimationClip& idle = fbx.animations[1];
    CHECK(idle.name == "idle");
    CHECK(idle.skeleton == 0);
    CHECK(idle.duration == doctest::Approx(2.0));
    for (const AnimationChannel& channel : idle.channels)
    {
        CHECK((channel.joint == "mixamorig:Hips_01" || channel.joint == "mixamorig:Spine_02"));
    }
}

TEST_CASE("a Mixamo FBX downloaded without skin imports its rig as a skeleton for its takes")
{
    std::vector<std::string> dependencies;
    const ModelData fbx = load("test:/fbx/humanoid_mixamo_anim.fbx", &dependencies);
    const ModelData gltf = load("test:/gltf/humanoid_a.gltf");
    CHECK(dependencies == std::vector<std::string>{"test:/fbx/humanoid_mixamo_anim.fbx"});
    CHECK(fbx.meshes.empty());
    CHECK(fbx.materials.empty());
    REQUIRE(fbx.skins.size() == 1);
    const Skeleton& skeleton = fbx.skins[0];
    CHECK(skeleton.name == "mixamorig:Hips");
    checkSameRig(skeleton, gltf.skins[0], false);
    CHECK(mappedBones(skeleton.rig) == 54);

    REQUIRE(fbx.animations.size() == 1); // "Take 001" has no keyframes
    const AnimationClip& clip = fbx.animations[0];
    CHECK(clip.name == "mixamo.com");
    CHECK(clip.skeleton == 0);
    CHECK(clip.duration == doctest::Approx(1.0));
    // The hips curve in centimetres arrives in metres.
    const auto hips = std::find_if(clip.channels.begin(), clip.channels.end(), [](const AnimationChannel& c) {
        return c.joint == "mixamorig:Hips" && c.path == AnimationPath::Translation;
    });
    REQUIRE(hips != clip.channels.end());
    CHECK(near(Vec3(hips->values.back()), Vec3(0.0f, 1.0f, 1.0f)));
}

TEST_CASE("an Unreal-style FBX rig with z up matches its glTF counterpart and its rig map")
{
    const ModelData fbx = load("test:/fbx/humanoid_ue.fbx");
    const ModelData gltf = load("test:/gltf/humanoid_b.gltf");
    REQUIRE(fbx.skins.size() == 1);
    checkSameRig(fbx.skins[0], gltf.skins[0], false);
    REQUIRE(fbx.meshes.size() == 1);
    const Vec3 pelvis =
        Vec3(restPose(fbx.skins[0])[static_cast<usize>(jointNamed(fbx.skins[0], "pelvis"))][3]);
    CHECK(vertexAt(fbx.meshes[0], pelvis + Vec3(0.0f, 0.1f, 0.0f)) != nullptr); // skinned vertices are y up
    REQUIRE(fbx.animations.size() == 1);
    CHECK(fbx.animations[0].name == "wave");
    CHECK(fbx.animations[0].skeleton == 0);
}

TEST_CASE("Mixamo names with a namespace and exporter suffixes map like the plain names")
{
    const ModelData gltf = load("test:/gltf/humanoid_a.gltf");
    Skeleton renamed = gltf.skins[0];
    for (usize j = 0; j < renamed.joints.size(); ++j)
    {
        renamed.joints[j].name = std::format("{}_{}", renamed.joints[j].name, 40 + j);
    }
    RigMapReport report;
    const RigMap rig = generateRigMap(renamed, &report);
    CHECK(report.humanoid);
    CHECK(rig.bones == gltf.skins[0].rig.bones);
    CHECK(mappedBones(rig) == 54);
    CHECK(renamed.joints[0].name == "mixamorig:Hips_40"); // the joint keeps its name
}

TEST_CASE("model files are recognised by extension and loaded by the matching importer")
{
    CHECK(isModelFile("game:/a.fbx"));
    CHECK(isModelFile("game:/a.FBX"));
    CHECK(isModelFile("game:/a.glb"));
    CHECK(isModelFile("game:/a.Gltf"));
    CHECK_FALSE(isModelFile("game:/a.fbx.import.json"));
    CHECK_FALSE(isModelFile("game:/fbx"));
    CHECK(importSettingsKindOf("game:/a.Fbx") == ImportSettingsKind::Model);
    CHECK(load("test:/fbx/quad.fbx").meshes.size() == 1);
    CHECK(load("test:/gltf/binary.glb").meshes.size() == 1);
}

TEST_CASE("FBX errors are reported, and truncated or mutated files fail cleanly")
{
    VirtualFileSystem data;
    mountTestData(data);
    std::string error;
    CHECK_FALSE(loadFbx(data, "test:/fbx/missing.fbx", &error).has_value());
    CHECK(error.find("test:/fbx/missing.fbx: ") == 0);
    CHECK_FALSE(loadFbx(data, "test:/gltf/textures/checker.png", &error).has_value());
    CHECK_FALSE(error.empty());

    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("fuzz", directory.path, MountAccess::ReadWrite) == FileError::None);
    REQUIRE(files.writeFile("fuzz:/empty.fbx", {}) == FileError::None);
    CHECK_FALSE(loadFbx(files, "fuzz:/empty.fbx", &error).has_value());

    u32 state = 0x2545F491u; // xorshift32, fixed seed
    const auto next = [&] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    for (const std::string_view fixture : {"test:/fbx/humanoid_mixamo.fbx", "test:/fbx/embedded.fbx"})
    {
        INFO(fixture);
        std::vector<std::byte> bytes;
        REQUIRE(data.readFile(fixture, bytes) == FileError::None);
        for (u32 i = 1; i < 48; ++i)
        {
            const std::vector<std::byte> truncated(
                bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(bytes.size() * i / 48));
            REQUIRE(files.writeFile("fuzz:/case.fbx", truncated) == FileError::None);
            error.clear();
            if (!loadFbx(files, "fuzz:/case.fbx", &error))
            {
                CHECK(error.find("fuzz:/case.fbx: ") == 0);
            }
        }
        for (u32 i = 0; i < 64; ++i)
        {
            std::vector<std::byte> mutated = bytes;
            for (u32 m = 0; m < 1 + i % 8; ++m)
            {
                mutated[next() % mutated.size()] = static_cast<std::byte>(next() & 0xFF);
            }
            REQUIRE(files.writeFile("fuzz:/case.fbx", mutated) == FileError::None);
            error.clear();
            if (!loadFbx(files, "fuzz:/case.fbx", &error))
            {
                CHECK(error.find("fuzz:/case.fbx: ") == 0);
            }
        }
    }
}

TEST_CASE("the cooker imports FBX models into the same sub-assets as glTF models")
{
    test::AssetProject project;
    const std::filesystem::path source = utf8Path(ILLUSION_TEST_DATA_DIR) / "fbx";
    std::filesystem::create_directories(project.directory.path / "game" / "fbx");
    for (const char* name : {"humanoid_mixamo.fbx", "embedded.fbx"})
    {
        std::filesystem::copy_file(source / name, project.directory.path / "game" / "fbx" / name);
    }
    REQUIRE(project.files.writeText(
                importSettingsPath("game:/fbx/humanoid_mixamo.fbx"),
                R"({"format": "illusion.import", "version": 3, "model": {"scale": 2}})") == FileError::None);
    const CookResult result = cookAssets(project.files, "game:/fbx", "cache");
    CHECK(result.models == 2);
    CHECK(result.errors.empty());
    // FBX imports have a cache key of their own, so a change of either importer leaves the other's cache.
    const AssetDatabase cache(project.files, "cache");
    CHECK(project.files.exists(cache.cachePath("game:/fbx/embedded.fbx", "fbx:1")));
    CHECK_FALSE(project.files.exists(cache.cachePath("game:/fbx/embedded.fbx", "gltf:4")));

    const std::filesystem::path archive = project.directory.path / "cooked.illpak";
    REQUIRE(packDirectory(project.directory.path / "cache", archive) == FileError::None);
    VirtualFileSystem shipped;
    REQUIRE(shipped.mountArchive("cache", archive) == FileError::None);
    AssetDatabase database(shipped, "cache", false);
    std::string error;
    const std::optional<ModelData> model = database.loadModel("game:/fbx/humanoid_mixamo.fbx", &error);
    INFO(error);
    REQUIRE(model.has_value());
    CHECK(database.statistics().imports == 0);
    REQUIRE(model->skins.size() == 1);
    REQUIRE(model->animations.size() == 2);
    CHECK(model->animations[0].name == "walk");
    CHECK(model->skins[0].rig.find("hips") == 0);
    // The sidecar's scale applies: the hips stand at 2 m.
    CHECK(Vec3(restPose(model->skins[0])[0][3]).y == doctest::Approx(2.0).epsilon(1e-4));
    const std::optional<ModelData> embedded = database.loadModel("game:/fbx/embedded.fbx", &error);
    REQUIRE(embedded.has_value());
    CHECK(embedded->images.size() == 1);
}
