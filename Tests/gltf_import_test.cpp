#define CGLTF_IMPLEMENTATION
#include "ThirdParty/cgltf.h"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>

int main() {
    // Minimal real glTF 2.0 document containing a mesh, vertex joint/weight
    // attributes, inverse-bind matrix, and a POSITION morph target.
    const std::string document = R"GLTF({
      "asset":{"version":"2.0","generator":"Novaingine regression fixture"},
      "buffers":[{
        "byteLength":204,
        "uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAABAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAM3MTD4AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/"
      }],
      "bufferViews":[
        {"buffer":0,"byteOffset":0,"byteLength":36},
        {"buffer":0,"byteOffset":36,"byteLength":12},
        {"buffer":0,"byteOffset":48,"byteLength":48},
        {"buffer":0,"byteOffset":96,"byteLength":6},
        {"buffer":0,"byteOffset":104,"byteLength":36},
        {"buffer":0,"byteOffset":140,"byteLength":64}
      ],
      "accessors":[
        {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
        {"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},
        {"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},
        {"bufferView":3,"componentType":5123,"count":3,"type":"SCALAR"},
        {"bufferView":4,"componentType":5126,"count":3,"type":"VEC3"},
        {"bufferView":5,"componentType":5126,"count":1,"type":"MAT4"}
      ],
      "meshes":[{
        "name":"SkinMorphTriangle",
        "primitives":[{
          "attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},
          "indices":3,
          "targets":[{"POSITION":4}]
        }],
        "weights":[0.0],
        "extras":{"targetNames":["RaiseTip"]}
      }],
      "skins":[{"name":"SingleJointSkin","joints":[1],"skeleton":1,"inverseBindMatrices":5}],
      "nodes":[
        {"name":"MeshNode","mesh":0,"skin":0,"children":[1]},
        {"name":"RootJoint"}
      ],
      "scenes":[{"nodes":[0]}],
      "scene":0
    })GLTF";

    cgltf_options options{};
    cgltf_data* data = nullptr;
    const cgltf_result parsed = cgltf_parse(
        &options, document.data(), document.size(), &data);
    if (parsed != cgltf_result_success || data == nullptr) {
        std::cerr << "cgltf_parse failed: " << static_cast<int>(parsed) << "\n";
        return 1;
    }

    const cgltf_result buffers = cgltf_load_buffers(&options, data, nullptr);
    if (buffers != cgltf_result_success) {
        std::cerr << "cgltf_load_buffers failed: " << static_cast<int>(buffers) << "\n";
        cgltf_free(data);
        return 1;
    }

    const cgltf_result validated = cgltf_validate(data);
    if (validated != cgltf_result_success) {
        std::cerr << "cgltf_validate failed: " << static_cast<int>(validated) << "\n";
        cgltf_free(data);
        return 1;
    }

    assert(data->meshes_count == 1);
    assert(data->skins_count == 1);
    assert(data->nodes_count == 2);
    assert(data->nodes[0].mesh == &data->meshes[0]);
    assert(data->nodes[0].skin == &data->skins[0]);
    assert(data->skins[0].joints_count == 1);
    assert(data->skins[0].joints[0] == &data->nodes[1]);
    assert(data->skins[0].inverse_bind_matrices != nullptr);
    assert(data->skins[0].inverse_bind_matrices->count == 1);

    const cgltf_primitive& primitive = data->meshes[0].primitives[0];
    assert(primitive.attributes_count == 3);
    assert(primitive.targets_count == 1);
    assert(primitive.targets[0].attributes_count == 1);
    assert(primitive.targets[0].attributes[0].data == &data->accessors[4]);

    // Decode the base positions and morph deltas from the fixture buffer.
    cgltf_float basePositions[9]{};
    cgltf_float morphDeltas[9]{};
    cgltf_float inverseBind[16]{};
    assert(cgltf_accessor_unpack_floats(&data->accessors[0], basePositions, 9) == 9);
    assert(cgltf_accessor_unpack_floats(&data->accessors[4], morphDeltas, 9) == 9);
    assert(cgltf_accessor_unpack_floats(
        data->skins[0].inverse_bind_matrices, inverseBind, 16) == 16);
    assert(std::fabs(basePositions[3] - 1.0f) < 0.0001f);
    assert(std::fabs(morphDeltas[7] - 0.2f) < 0.0001f);
    assert(std::fabs(inverseBind[0] - 1.0f) < 0.0001f);
    assert(std::fabs(inverseBind[5] - 1.0f) < 0.0001f);
    assert(std::fabs(inverseBind[10] - 1.0f) < 0.0001f);
    assert(std::fabs(inverseBind[15] - 1.0f) < 0.0001f);

    cgltf_free(data);
    std::cout << "Novaingine glTF skin/morph import fixture passed\n";
    return 0;
}
