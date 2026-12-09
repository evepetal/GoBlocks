# What engine/geometry needs to read glTF model files: cgltf, one header,
# downloaded at configure time from a pinned release and checked against
# its SHA-256, so a changed upstream file stops the build instead of
# slipping in. Listed with its licence in THIRD_PARTY_NOTICES.md. OBJ files
# are read by our own code (engine/geometry/mesh_file.cpp).
#
# Not part of the prebuilt dependency bundle: there is nothing to compile
# ahead of time.

set(GOBLOCKS_MESH_DIR ${CMAKE_BINARY_DIR}/third_party/mesh)

# cgltf v1.15, https://github.com/jkuhlmann/cgltf (MIT).
set(GOBLOCKS_CGLTF_TAG v1.15)
file(DOWNLOAD https://raw.githubusercontent.com/jkuhlmann/cgltf/${GOBLOCKS_CGLTF_TAG}/cgltf.h
     ${GOBLOCKS_MESH_DIR}/cgltf/cgltf.h
     EXPECTED_HASH SHA256=e378a21c084bf1f288bb799de827bb26906efb024255f1ecf1705ea13f11c6ec)
