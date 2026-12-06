#include "render/material_system.h"
#include "object/model_3ds.h"
#include "core/logger.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {

// Czy plik tekstury ma kanał alfa - z nagłówka, bez wczytywania obrazu (DDS: flagi formatu, TGA: typ obrazu i 32 bity
// na piksel). Model z alfą (liście) dostaje materiał z progiem alfy.
bool textureHasAlpha(const std::string& path) {
    if (path.empty()) {
        return false;
    }

    FILE* file = fopen(path.c_str(), "rb");
    if (!file) {
        return false;
    }

    const auto closeFile = [&]() {
        fclose(file);
    };

    std::string extension = path.substr(path.find_last_of('.') + 1);
    for (char& c : extension) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    if (extension == "dds") {
        char magic[4] = {};
        char header[124] = {};
        fread(magic, 1, 4, file);
        fread(header, 1, 124, file);
        closeFile();

        if (std::string(magic, 4) != "DDS ") {
            return false;
        }

        auto read32 = [](const char* h, int off) -> uint32_t {
            return uint32_t(uint8_t(h[off]))
                 | (uint32_t(uint8_t(h[off + 1])) << 8)
                 | (uint32_t(uint8_t(h[off + 2])) << 16)
                 | (uint32_t(uint8_t(h[off + 3])) << 24);
        };

        uint32_t pfFlags = read32(header, 76);
        if (pfFlags & 1u) {
            return true;
        }
        if (pfFlags & 4u) {
            uint32_t fourCC = read32(header, 80);
            return fourCC == 0x33545844u || fourCC == 0x35545844u;
        }
        return false;
    }

    if (extension == "tga") {
        char tga[18] = {};
        fread(tga, 1, 18, file);
        closeFile();
        return (tga[1] == 0 && (tga[2] == 2 || tga[2] == 10)) && tga[16] == 32;
    }

    closeFile();
    return false;
}

} // namespace

namespace engine3d {

Material Convert3dsMaterialToEngineMaterial(const Model3ds::tMaterialInfo& mat3ds) {
    Material mat;
    mat.name = mat3ds.name;
    mat.shaderProgram = "default";
    mat.depthTest = true;

    const bool usesAlpha = mat3ds.transparency < 0.99f
        || !mat3ds.opacityMapPath.empty()
        || textureHasAlpha(mat3ds.texturePath);

    mat.blendMode = usesAlpha ? BlendMode::Alpha : BlendMode::Disabled;
    mat.depthWrite = !usesAlpha;
    mat.cullMode = (usesAlpha || mat3ds.twoSided) ? CullMode::Disabled : CullMode::Back;
    return mat;
}

} // namespace engine3d

namespace engine3d {

enum M3D_ENUM {
    NULL_CHUNK                  = 0x0000,
    VERSION                     = 0x0002,
    M3D_KFVERSION               = 0x0005,
    COLOR_F                     = 0x0010,
    COLOR_24                    = 0x0011,
    LIN_COLOR_24                = 0x0012,
    LIN_COLOR_F                 = 0x0013,
    INT_PERCENTAGE              = 0x0030,
    FLOAT_PERCENTAGE            = 0x0031,
    MASTERSCALE                 = 0x0100,
    M3DMAGIC                    = 0x4D4D,
    SMAGIC                      = 0x2D2D,
    LMAGIC                      = 0x2D3D,
    MLIBMAGIC                   = 0x3DAA,
    MATMAGIC                    = 0x3DFF,
    CMAGIC                      = 0xC23D,
    OBJECTINFO                  = 0x3D3D,
    EDIT_MESHVER                = 0x3D3E,
    LO_SHADOW_BIAS              = 0x1400,
    HI_SHADOW_BIAS              = 0x1410,
    SHADOW_MAP_SIZE             = 0x1420,
    SHADOW_SAMPLES              = 0x1430,
    SHADOW_RANGE                = 0x1440,
    SHADOW_FILTER               = 0x1450,
    RAY_BIAS                    = 0x1460,
    O_CONSTS                    = 0x1500,
    BIT_MAP                     = 0x1100,
    SOLID_BGND                  = 0x1200,
    V_GRADIENT                  = 0x1300,
    USE_BIT_MAP                 = 0x1101,
    USE_SOLID_BGND              = 0x1201,
    USE_V_GRADIENT              = 0x1301,
    AMBIENT_LIGHT               = 0x2100,
    FOG                         = 0x2200,
    FOG_BGND                    = 0x2210,
    LAYER_FOG                   = 0x2302,
    DISTANCE_CUE                = 0x2300,
    DCUE_BGND                   = 0x2310,
    USE_FOG                     = 0x2201,
    USE_LAYER_FOG               = 0x2303,
    USE_DISTANCE_CUE            = 0x2301,
    POLY_2D                     = 0x5000,
    SHAPE_OK                    = 0x5010,
    SHAPE_NOT_OK                = 0x5011,
    SHAPE_HOOK                  = 0x5020,
    PATH_3D                     = 0x6000,
    PATH_MATRIX                 = 0x6005,
    SHAPE_2D                    = 0x6010,
    M_SCALE                     = 0x6020,
    M_TWIST                     = 0x6030,
    M_TEETER                    = 0x6040,
    M_FIT                       = 0x6050,
    M_BEVEL                     = 0x6060,
    XZ_CURVE                    = 0x6070,
    YZ_CURVE                    = 0x6080,
    INTERPCT                    = 0x6090,
    DEFORM_LIMIT                = 0x60A0,
    USE_CONTOUR                 = 0x6100,
    USE_TWEEN                   = 0x6110,
    USE_SCALE                   = 0x6120,
    USE_TWIST                   = 0x6130,
    USE_TEETER                  = 0x6140,
    USE_FIT                     = 0x6150,
    USE_BEVEL                   = 0x6160,
    DEFAULT_VIEW                = 0x3000,
    VIEW_TOP                    = 0x3010,
    VIEW_BOTTOM                 = 0x3020,
    VIEW_LEFT                   = 0x3030,
    VIEW_RIGHT                  = 0x3040,
    VIEW_FRONT                  = 0x3050,
    VIEW_BACK                   = 0x3060,
    VIEW_USER                   = 0x3070,
    VIEW_CAMERA                 = 0x3080,
    VIEW_WINDOW                 = 0x3090,
    VIEWPORT_LAYOUT_OLD         = 0x7000,
    VIEWPORT_DATA_OLD           = 0x7010,
    VIEWPORT_LAYOUT             = 0x7001,
    VIEWPORT_DATA               = 0x7011,
    VIEWPORT_DATA_3             = 0x7012,
    VIEWPORT_SIZE               = 0x7020,
    NETWORK_VIEW                = 0x7030,
    MATERIAL                    = 0xAFFF,
    MAT_NAME                    = 0xA000,
    MAT_AMBIENT                 = 0xA010,
    MAT_DIFFUSE                 = 0xA020,
    MAT_SPECULAR                = 0xA030,
    MAT_SHININESS               = 0xA040,
    MAT_SHIN2PCT                = 0xA041,
    MAT_TRANSPARENCY            = 0xA050,
    MAT_XPFALL                  = 0xA052,
    MAT_REFBLUR                 = 0xA053,
    MAT_SELF_ILLUM              = 0xA080,
    MAT_TWO_SIDE                = 0xA081,
    MAT_DECAL                   = 0xA082,
    MAT_ADDITIVE                = 0xA083,
    MAT_SELF_ILPCT              = 0xA084,
    MAT_WIRE                    = 0xA085,
    MAT_WIRESIZE                = 0xA087,
    MAT_FACEMAP                 = 0xA088,
    MAT_XPFALLIN                = 0xA08A,
    MAT_PHONGSOFT               = 0xA08C,
    MAT_WIREABS                 = 0xA08E,
    MAT_SHADING                 = 0xA100,
    MAT_TEXMAP                  = 0xA200,
    MAT_SPECMAP                 = 0xA204,
    MAT_OPACMAP                 = 0xA210,
    MAT_REFLMAP                 = 0xA220,
    MAT_BUMPMAP                 = 0xA230,
    MAP_USE_XPFALL              = 0xA240,
    MAT_USE_REFBLUR             = 0xA250,
    MAT_MAPFILE                 = 0xA300,
    MAT_ACUBIC                  = 0xA310,
    MAT_SXP_TEXT_DATA           = 0xA320,
    MAT_SXP_TEXT2_DATA          = 0xA321,
    MAT_SXP_OPAC_DATA           = 0xA322,
    MAT_SXP_BUMP_DATA           = 0xA324,
    MAT_SXP_SPEC_DATA           = 0xA325,
    MAT_SXP_SHIN_DATA           = 0xA326,
    MAT_SXP_SELFI_DATA          = 0xA328,
    MAT_SXP_TEXTMASK_DATA       = 0xA32A,
    MAT_SXP_TEXT2MASK_DATA      = 0xA32C,
    MAT_SXP_OPACMASK_DATA       = 0xA32E,
    MAT_SXP_BUMPMASK_DATA       = 0xA330,
    MAT_SXP_SPECMASK_DATA       = 0xA332,
    MAT_SXP_SHINMASK_DATA       = 0xA334,
    MAT_SXP_SELFIMASK_DATA      = 0xA336,
    MAT_SXP_REFLMASK_DATA       = 0xA338,
    MAT_TEX2MAP                 = 0xA33A,
    MAT_SHINMAP                 = 0xA33C,
    MAT_SELFIMAP                = 0xA33D,
    MAT_TEXMASK                 = 0xA33E,
    MAT_TEX2MASK                = 0xA340,
    MAT_OPACMASK                = 0xA342,
    MAT_BUMPMASK                = 0xA344,
    MAT_SHINMASK                = 0xA346,
    MAT_SPECMASK                = 0xA348,
    MAT_SELFIMASK               = 0xA34A,
    MAT_REFLMASK                = 0xA34C,
    MAT_MAPTILING               = 0xA351,
    MAT_MAPTEXBLUR              = 0xA353,
    MAT_MAP_USCALE              = 0xA354,
    MAT_MAP_VSCALE              = 0xA356,
    MAT_MAP_UOFFSET             = 0xA358,
    MAT_MAP_VOFFSET             = 0xA35A,
    MAT_MAP_ANG                 = 0xA35C,
    MAT_MAP_COL1                = 0xA360,
    MAT_MAP_COL2                = 0xA362,
    MAT_MAP_RCOL                = 0xA364,
    MAT_MAP_GCOL                = 0xA366,
    MAT_MAP_BCOL                = 0xA368,
    OBJECT                      = 0x4000,
    OBJJECT_HIDDEN              = 0x4010,
    OBJECT_VIS_LOFTER           = 0x4011,
    OBJECT_DOESNT_CAST          = 0x4012,
    OBJECT_MATTE                = 0x4013,
    OBJECT_FAST                 = 0x4014,
    OBJECT_PROCEDURAL           = 0x4015,
    OBJECT_FROZEN               = 0x4016,
    OBJECT_DONT_RECVSHADOW      = 0x4017,
    OBJECT_MESH                 = 0x4100,
    OBJECT_VERTICES             = 0x4110,
    OBJECT_POINT_FLAG_ARRAY     = 0x4111,
    OBJECT_FACES                = 0x4120,
    OBJECT_MATERIAL             = 0x4130,
    OBJECT_UV                   = 0x4140,
    OBJECT_SMOOTHGROUP          = 0x4150,
    OBJECT_MATRIX               = 0x4160,
    OBJECT_MESH_COLOR           = 0x4165,
    OBJECT_MESH_TEXTURE_INFO    = 0x4170,
    OBJECT_MSH_BOXMAP           = 0x4190,
    OBJECT_DIRECT_LIGHT         = 0x4600,
    OBJECT__DL_OFF              = 0x4620,
    OBJECT__DL_OUTER_RANGE      = 0x465A,
    OBJECT__DL_INNER_RANGE      = 0x4659,
    OBJECT__DL_MULTIPLIER       = 0x465B,
    OBJECT__DL_EXCLUDE          = 0x4654,
    OBJECT__DL_ATTENUATE        = 0x4625,
    OBJECT__DL_SPOTLIGHT        = 0x4610,
    OBJECT__DL_SPOT_ROLL        = 0x4656,
    OBJECT__DL_SHADOWED         = 0x4630,
    OBJECT__DL_LOCAL_SHADOW2    = 0x4641,
    OBJECT__DL_SEE_CONE         = 0x4650,
    OBJECT__DL_SPOT_RECTANGULAR = 0x4651,
    OBJECT__DL_SPOT_ASPECT      = 0x4657,
    OBJECT__DL_SPOT_PROJECTOR   = 0x4653,
    OBJECT__DL_SPOT_OVERSHOOT   = 0x4652,
    OBJECT__DL_RAY_BIAS         = 0x4658,
    OBJECT__DL_RAYSHAD          = 0x4627,
    OBJECT_CAMERA               = 0x4700,
    OBJECT__CAM_SEE_CONE        = 0x4710,
    OBJECT__CAM_RANGES          = 0x4720,
    KEYFRAME                    = 0xB000,
    KEYFRAME_HEADER             = 0xB00A,
    KEYFRAME_AMBIENT_NODE_TAG   = 0xB001,
    KEYFRAME_MESH_INFO          = 0xB002,
    KEYFRAME_CAMERA_INFO        = 0xB003,
    KEYFRAME_CAMERA_TARGET      = 0xB004,
    KEYFRAME_LIGHT_NODE_TAG     = 0xB005,
    KEYFRAME_L_TARGET_NODE_TAG  = 0xB006,
    KEYFRAME_SPOTLIGHT_NODE_TAG = 0xB007,
    KEYFRAME_START_AND_END      = 0xB008,
    KEYFRAME_CURTIME            = 0xB009,
    KEYFRAME_OBJECT_NAME        = 0xB010,
    KEYFRAME_INSTANCE_NAME      = 0xB011,
    KEYFRAME_PIVOT              = 0xB013,
    KEYFRAME_BOUNDBOX           = 0xB014,
    KEYFRAME_MORPH_SMOOTH       = 0xB015,
    KEYFRAME_POSITION_TRACK_TAG = 0xB020,
    KEYFRAME_ROTATION_TRACK_TAG = 0xB021,
    KEYFRAME_SCALE_TRACK_TAG    = 0xB022,
    KEYFRAME_FOV_TRACK_TAG      = 0xB023,
    KEYFRAME_ROLL_TRACK_TAG     = 0xB024,
    KEYFRAME_COL_TRACK_TAG      = 0xB025,
    KEYFRAME_MORPH_TRACK_TAG    = 0xB026,
    KEYFRAME_HOT_TRACK_TAG      = 0xB027,
    KEYFRAME_FALL_TRACK_TAG     = 0xB028,
    KEYFRAME_HIDE_TRACK_TAG     = 0xB029,
    KEYFRAME_NODEID             = 0xB030
};

// Zeruje liczby bliskie 0 (szum zapisu w pliku - np. -0.0000001 w osi obrotu).
static float roundFloat(float number) {
    if (number > 0 && number < 0.001f) number = 0;
    if (number < 0 && number > -0.001f) number = 0;
    return number;
}

// Pusty model; bufor nagłówka pomocniczych chunków na własność obiektu.
Model3ds::Model3ds() {
    ray = 1.0f;
    modelLoaded = false;
    tempChunkOwner_ = std::make_unique<tChunk>();
    tempChunk = tempChunkOwner_.get();
}

Model3ds::~Model3ds() {
    unload();
}

// Zapomina wczytane materiały i obiekty (siatki GPU zwalnia MeshManager).
bool Model3ds::unload() {
    if (modelLoaded) {
        materialList.clear();
        objectList.clear();
        modelLoaded = false;
    }
    return true;
}

// Wczytuje plik .3ds. Format to drzewo "chunków": każdy ma 2 bajty ID i 4 bajty długości (z nagłówkiem), a w środku
// dane albo kolejne chunki. Czytamy rekurencyjnie (processNextChunk); nieznane chunki przeskakujemy po długości.
// Po wczytaniu: ścieżki tekstur, normalne i siatki dla GPU.
bool Model3ds::load(const std::string& name) {
    ray = 1.0f;
    if (name.empty()) {
        LOG_ERROR("[Model3ds] nie podano nazwy pliku");
        return false;
    }
    if (modelLoaded)
        unload();

    numOfObjects = 0;
    numOfMaterials = 0;
    numberOfFrames = 0;
    currentFrame = 0;
    masterScale = 0.0f;
    keyNumberOfNodes = 0;

    filePointer = fopen(name.c_str(), "rb");
    if (!filePointer) {
        LOG_ERROR("[Model3ds] nie można otworzyć pliku: {}", name);
        return false;
    }

    auto rootChunk = std::make_unique<tChunk>();
    currentChunk = rootChunk.get();
    readChunk(currentChunk);
    if (currentChunk->ID != M3DMAGIC) {
        LOG_ERROR("[Model3ds] to nie jest poprawny plik 3DS: {}", name);
        return false;
    }

    processNextChunk(currentChunk);
    applyTrackHierarchy();

    cleanUp();
    modelLoaded = true;

    resolveTexturePaths(name);

    for (auto& obj : objectList) {
        if (obj->numOfVerts > 0) {
            buildMeshData(obj.get());
        }
    }

    return true;
}

// Pliki tekstur: nazwa z 3DS (często WIELKIMI literami, w formacie 8.3 z czasów DOS) szukana małymi literami obok
// modelu i we wspólnym katalogu ../../textures/, z kolejnymi rozszerzeniami (.dds, .bmp, .tga, .png, .jpg).
void Model3ds::resolveTexturePaths(const std::string& modelPath) {
    size_t slashPos = modelPath.find_last_of("/\\");
    std::string dir = (slashPos != std::string::npos)
        ? modelPath.substr(0, slashPos + 1) : "./";

    auto tryOpen = [](const std::string& path) -> bool {
        FILE* f = fopen(path.c_str(), "rb");
        if (f) { fclose(f); return true; }
        return false;
    };

    // Stare modele 3DS często wskazują plik, który dziś ma inną końcówkę (DREWNO.BMP -> drewno.dds) albo leży
    // we wspólnym katalogu tekstur (assets/textures obok assets/models/3ds). Szukamy po kolei:
    //   katalog modelu: nazwa z pliku, małymi literami, ta sama nazwa z innymi końcówkami;
    //   ../../textures/ względem modelu: to samo.
    auto findTexture = [&](const std::string& file) -> std::string {
        std::string lower = file;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
        const size_t dot = lower.find_last_of('.');
        const std::string stem = dot == std::string::npos ? lower : lower.substr(0, dot);
        for (const std::string& base : {dir, dir + "../../textures/"}) {
            for (const std::string& name : {file, lower}) {
                if (tryOpen(base + name)) return base + name;
            }
            for (const char* ext : {".dds", ".bmp", ".tga", ".png", ".jpg"}) {
                if (tryOpen(base + stem + ext)) return base + stem + ext;
            }
        }
        return {};
    };

    for (auto& mat : materialList) {
        if (mat->textureFile.empty()) continue;
        mat->texturePath = findTexture(mat->textureFile);
        if (mat->texturePath.empty()) LOG_WARN("3DS {}: brak tekstury {}", modelPath, mat->textureFile);

        if (!mat->opacityMapPath.empty()) {
            std::string opResolved = dir + mat->opacityMapPath;
            if (tryOpen(opResolved)) {
                mat->opacityMapPath = opResolved;
            } else {
                mat->opacityMapPath.clear();
            }
        }
    }
}

// Siatka dla silnika z danych obiektu 3DS: wierzchołki (pozycja, normalna, UV) i indeksy trójkątów.
void Model3ds::buildMeshData(t3DObject* object) {
    auto& mesh = object->mesh;
    mesh.vertices.resize(object->numOfVerts);
    mesh.indices.resize(object->numOfFaces * 3);

    float maxDistSq = 0.0f;
    for (int i = 0; i < object->numOfVerts; i++) {
        Vertex& v = mesh.vertices[i];
        v.position[0] = object->pVerts[i].x;
        v.position[1] = object->pVerts[i].y;
        v.position[2] = object->pVerts[i].z;
        if (!object->pNormals.empty()) {
            v.normal[0] = object->pNormals[i].x;
            v.normal[1] = object->pNormals[i].y;
            v.normal[2] = object->pNormals[i].z;
        }
        v.color = {1.0f, 1.0f, 1.0f};
        if (object->numTexVertex > 0 && !object->pTexVerts.empty()) {
            v.texCoord = object->pTexVerts[i];
        }

        float dsq = object->pVerts[i].x * object->pVerts[i].x +
                    object->pVerts[i].y * object->pVerts[i].y +
                    object->pVerts[i].z * object->pVerts[i].z;
        if (dsq > maxDistSq) maxDistSq = dsq;
    }
    if (maxDistSq > ray) ray = std::sqrt(maxDistSq);

    for (int i = 0; i < object->numOfFaces; i++) {
        mesh.indices[i * 3 + 0] = static_cast<uint32_t>(object->pFaces[i].vertIndex[0]);
        mesh.indices[i * 3 + 1] = static_cast<uint32_t>(object->pFaces[i].vertIndex[1]);
        mesh.indices[i * 3 + 2] = static_cast<uint32_t>(object->pFaces[i].vertIndex[2]);
    }
}

// Zamyka plik po wczytaniu.
void Model3ds::cleanUp() {
    if (filePointer) {
        fclose(filePointer);
        filePointer = nullptr;
    }
    currentChunk = nullptr;
    tempChunkOwner_.reset();
    tempChunk = nullptr;
}

void Model3ds::readChunkBytes(tChunk* chunk, void* data, size_t size) {
    chunk->bytesRead += static_cast<unsigned int>(fread(data, 1, size, filePointer));
}

void Model3ds::readChunkString(tChunk* chunk, char* buffer) {
    chunk->bytesRead += static_cast<unsigned int>(getString(buffer));
}

// Nagłówek chunka: ID (2 bajty) i długość (4 bajty); bytesRead liczy, ile chunka już przeczytano.
void Model3ds::readChunk(tChunk* chunk) {
    chunk->bytesRead = static_cast<unsigned int>(fread(&chunk->ID, 1, 2, filePointer));
    readChunkBytes(chunk, &chunk->length, 4);
}

// Czyta napis zakończony bajtem 0 (nazwy obiektów i materiałów); zwraca liczbę bajtów.
int Model3ds::getString(char* buffer) {
    int index = 0;
    fread(buffer, 1, 1, filePointer);
    while (*(buffer + index++) != 0) {
        fread(buffer + index, 1, 1, filePointer);
    }
    return static_cast<int>(strlen(buffer)) + 1;
}

// Kolor materiału: chunk z 3 bajtami RGB (0..255) -> float 0..1.
void Model3ds::readColorChunk(std::array<float, 4>& color, tChunk* chunk) {
    readChunk(tempChunk);
    unsigned char c[3];
    readChunkBytes(tempChunk, c, tempChunk->length - tempChunk->bytesRead);
    color[0] = c[0] / 255.0f;
    color[1] = c[1] / 255.0f;
    color[2] = c[2] / 255.0f;
    color[3] = 1.0f;
    chunk->bytesRead += tempChunk->bytesRead;
}

// Procent (np. przezroczystość, połysk) - jako liczba całkowita albo float, zależnie od ID chunka.
void Model3ds::readPercentageChunk(float& value, tChunk* chunk) {
    readChunk(tempChunk);
    char buffer[64] = {};

    if (tempChunk->ID == FLOAT_PERCENTAGE) {
        float percent = 0.0f;
        readChunkBytes(tempChunk, &percent, sizeof(float));
        value = 1.0f - percent;
    } else if (tempChunk->ID == INT_PERCENTAGE) {
        unsigned short percent = 0;
        readChunkBytes(tempChunk, &percent, sizeof(unsigned short));
        value = 1.0f - (static_cast<float>(percent) / 100.0f);
    } else {
        readChunkBytes(tempChunk, buffer, tempChunk->length - tempChunk->bytesRead);
    }

    chunk->bytesRead += tempChunk->bytesRead;
}

// Główna pętla po chunkach jednego poziomu: wersja, informacje o scenie, materiały, obiekty (siatki), klatki
// kluczowe animacji. Chunk z dziećmi - rekurencja; nieznany - przeskok jego reszty.
void Model3ds::processNextChunk(tChunk* previousChunk) {
    auto chunkStorage = std::make_unique<tChunk>();
    int version = 0;
    char buffer[50000] = {0};
    currentChunk = chunkStorage.get();

    while (previousChunk->bytesRead < previousChunk->length) {
        readChunk(currentChunk);

        switch (currentChunk->ID) {
        case VERSION:
            readChunkBytes(currentChunk, &version, currentChunk->length - currentChunk->bytesRead);
            if (version > 0x03)
                LOG_WARN("[Model3ds] wersja pliku > 3 (jest {}) - może wczytać się niepoprawnie", version);
            break;

        case OBJECTINFO:
            readChunk(tempChunk);
            readChunkBytes(tempChunk, &version, tempChunk->length - tempChunk->bytesRead);
            currentChunk->bytesRead += tempChunk->bytesRead;
            processNextChunk(currentChunk);
            break;

        case MATERIAL:
            numOfMaterials++;
            materialList.push_back(std::make_unique<tMaterialInfo>());
            processNextMaterialChunk(currentChunk);
            break;

        case OBJECT:
            numOfObjects++;
            objectList.push_back(std::make_unique<t3DObject>());
            readChunkString(currentChunk, buffer);
            objectList[numOfObjects - 1]->strName = buffer;
            processNextObjectChunk(objectList[numOfObjects - 1].get(), currentChunk);
            computeNormals(objectList[numOfObjects - 1].get());
            break;

        case KEYFRAME:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        case MASTERSCALE:
            readChunkBytes(currentChunk, &masterScale, 4);
            break;

        case AMBIENT_LIGHT:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        default:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;
        }

        previousChunk->bytesRead += currentChunk->bytesRead;
    }

    currentChunk = previousChunk;
}

// Chunki obiektu-siatki: wierzchołki, ściany (indeksy), UV, przypisanie materiału do ścian, macierz lokalna.
void Model3ds::processNextObjectChunk(t3DObject* object, tChunk* previousChunk) {
    auto chunkStorage = std::make_unique<tChunk>();
    int buffer[50000] = {0};
    currentChunk = chunkStorage.get();

    while (previousChunk->bytesRead < previousChunk->length) {
        readChunk(currentChunk);

        switch (currentChunk->ID) {
        case OBJECT_MESH:
            object->typ = MESH;
            processNextObjectChunk(object, currentChunk);
            break;

        case OBJECT_VERTICES:
            readVertices(object, currentChunk);
            break;

        case OBJECT_FACES:
            readVertexIndices(object, currentChunk);
            break;

        case OBJECT_MATERIAL:
            readObjectMaterial(object, currentChunk);
            break;

        case OBJECT_UV:
            readUVCoordinates(object, currentChunk);
            break;

        case OBJECT_MATRIX:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        case OBJECT_CAMERA:
            object->typ = CAMERA;
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        case OBJECT_DIRECT_LIGHT:
            object->typ = LIGHT;
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        case OBJECT_SMOOTHGROUP:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        default:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;
        }

        previousChunk->bytesRead += currentChunk->bytesRead;
    }

    currentChunk = previousChunk;
}

// Chunki materiału: nazwa, kolory (otoczenia, rozproszony, odbłysku), przezroczystość, plik tekstury, kafelkowanie UV.
void Model3ds::processNextMaterialChunk(tChunk* previousChunk) {
    auto chunkStorage = std::make_unique<tChunk>();
    char buffer[50000] = {0};
    currentChunk = chunkStorage.get();
    std::array<float, 4> color{0, 0, 0, 1};
    char n[256];


    while (previousChunk->bytesRead < previousChunk->length) {
        readChunk(currentChunk);

        switch (currentChunk->ID) {
        case MAT_NAME:
            readChunkBytes(currentChunk, n, currentChunk->length - currentChunk->bytesRead);
            materialList[numOfMaterials - 1]->name = n;
            break;

        case MAT_DIFFUSE: {
            auto* mat = materialList[numOfMaterials - 1].get();
            readColorChunk(color, currentChunk);
            mat->diffuseColor = color;
            break;
        }

        case MAT_AMBIENT: {
            auto* mat = materialList[numOfMaterials - 1].get();
            readColorChunk(color, currentChunk);
            mat->ambientColor = color;
            break;
        }

        case MAT_SPECULAR: {
            auto* mat = materialList[numOfMaterials - 1].get();
            readColorChunk(color, currentChunk);
            mat->specularColor = color;
            break;
        }

        case MAT_TEXMAP: {
            int saved = texMapType;
            texMapType = 1;
            processNextMaterialChunk(currentChunk);
            texMapType = saved;
            break;
        }

        case MAT_OPACMAP: {
            int saved = texMapType;
            texMapType = 2;
            processNextMaterialChunk(currentChunk);
            texMapType = saved;
            break;
        }

        case MAT_MAPFILE: {
            readChunkBytes(currentChunk, n, currentChunk->length - currentChunk->bytesRead);
            if (texMapType == 2) {
                materialList[numOfMaterials - 1]->opacityMapPath = n;
            } else {
                materialList[numOfMaterials - 1]->textureFile = n;
            }
            break;
        }

        case MAT_TWO_SIDE: {
            // Flaga dwustronności materiału
            materialList[numOfMaterials - 1]->twoSided = true;
            break;
        }

        case MAT_SHININESS:
        case MAT_SHIN2PCT:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        case MAT_TRANSPARENCY: {
            auto* mat = materialList[numOfMaterials - 1].get();
            readPercentageChunk(mat->transparency, currentChunk);
            break;
        }

        default:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;
        }

        previousChunk->bytesRead += currentChunk->bytesRead;
    }

    currentChunk = previousChunk;
}

// Lista wierzchołków: liczba (2 bajty) i po 3 float na wierzchołek. 3DS ma oś Z w górę - (x, y, z) z pliku staje się (x, z, -y) (silnik: Y w górę, układ prawoskrętny zostaje).
void Model3ds::readVertices(t3DObject* object, tChunk* previousChunk) {
    readChunkBytes(previousChunk, &(object->numOfVerts), 2);
    object->pVerts.assign(object->numOfVerts, Vec3{});

    std::vector<float> rawVerts(static_cast<size_t>(object->numOfVerts) * 3);
    readChunkBytes(previousChunk, rawVerts.data(), previousChunk->length - previousChunk->bytesRead);

    for (int i = 0; i < object->numOfVerts; i++) {
        object->pVerts[i].x = rawVerts[i * 3 + 0];
        object->pVerts[i].y = rawVerts[i * 3 + 2];
        object->pVerts[i].z = -rawVerts[i * 3 + 1];
    }
}

// Lista ścian: liczba, potem 3 indeksy wierzchołków + flagi na trójkąt (flagi pomijamy).
void Model3ds::readVertexIndices(t3DObject* object, tChunk* previousChunk) {
    unsigned short index = 0;
    readChunkBytes(previousChunk, &object->numOfFaces, 2);
    object->pFaces.assign(object->numOfFaces, tFace{});

    for (int i = 0; i < object->numOfFaces; i++) {
        for (int j = 0; j < 4; j++) {
            readChunkBytes(previousChunk, &index, sizeof(index));
            if (j < 3) {
                object->pFaces[i].vertIndex[j] = index;
            }
        }
    }
}

// Współrzędne tekstury: liczba i po 2 float na wierzchołek.
void Model3ds::readUVCoordinates(t3DObject* object, tChunk* previousChunk) {
    readChunkBytes(previousChunk, &object->numTexVertex, 2);
    object->pTexVerts.assign(object->numTexVertex, {});

    std::vector<float> rawUV(static_cast<size_t>(object->numTexVertex) * 2);
    readChunkBytes(previousChunk, rawUV.data(), previousChunk->length - previousChunk->bytesRead);

    for (int i = 0; i < object->numTexVertex; i++) {
        object->pTexVerts[i][0] = rawUV[i * 2 + 0];
        object->pTexVerts[i][1] = 1.0f - rawUV[i * 2 + 1];
    }
}

// Nazwa materiału i lista ścian, które go używają - obiekt pamięta numer materiału.
void Model3ds::readObjectMaterial(t3DObject* object, tChunk* previousChunk) {
    char strMaterial[255] = {0};
    int buffer[50000] = {0};

    readChunkString(previousChunk, strMaterial);

    for (int i = 0; i < numOfMaterials; i++) {
        if (strcmp(strMaterial, materialList[i]->name.c_str()) == 0) {
            object->materialIndex = i;
        }
    }

    readChunkBytes(previousChunk, buffer, previousChunk->length - previousChunk->bytesRead);
}

// Ścieżka animacji położenia obiektu (pozycja na klatkę kluczową).
void Model3ds::readKeyFramePositions(tChunk* previousChunk) {
    short frameNumber = 0, ignored = 0;
    long lunknown = 0;

    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));

    readChunkBytes(previousChunk, &(currentObject->positionFrames), sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));

    for (int i = 0; i <= (numberOfFrames + 1); i++) {
        currentObject->vPosition.push_back(Vec3());
        if (i < currentObject->positionFrames) {
            readChunkBytes(previousChunk, &frameNumber, sizeof(short));
            readChunkBytes(previousChunk, &lunknown, sizeof(long));

            float pos[3];
            readChunkBytes(previousChunk, pos, sizeof(float) * 3);

            Vec3 v;
            v.x = pos[0];
            v.y = pos[2];
            v.z = -pos[1];
            currentObject->vPosition[i] = v;
        } else {
            currentObject->vPosition[i] = currentObject->vPosition[currentObject->positionFrames - 1];
        }
    }
}

// Ścieżka obrotu: kąt i oś na klatkę kluczową. W pliku obroty są przyrostowe (każdy względem poprzedniego klucza) -
// rozkładamy kąt klucza równo na klatki między kluczami (kąt / liczba klatek), więc obrót w kolejnych klatkach się sumuje.
void Model3ds::readKeyFrameRotations(tChunk* previousChunk) {
    short frameNumber = 0, ignored = 0;
    long lunknown = 0;
    float rotationDegree = 0;
    std::vector<int> vFrameNumber;
    std::vector<float> vRotDegree;
    std::vector<Vec3> vRotation;

    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));

    readChunkBytes(previousChunk, &(currentObject->rotationFrames), sizeof(short));
    readChunkBytes(previousChunk, &ignored, sizeof(short));

    for (int i = 0; i < currentObject->rotationFrames; i++) {
        vRotation.push_back(Vec3());
        readChunkBytes(previousChunk, &frameNumber, sizeof(short));
        vFrameNumber.push_back(frameNumber);
        readChunkBytes(previousChunk, &lunknown, sizeof(long));
        readChunkBytes(previousChunk, &rotationDegree, sizeof(float));
        rotationDegree = rotationDegree * (180.0f / PI);
        vRotDegree.push_back(rotationDegree);

        float rot[3];
        readChunkBytes(previousChunk, rot, sizeof(float) * 3);

        Vec3 v;
        v.x = roundFloat(rot[0]);
        v.y = roundFloat(rot[1]);
        v.z = roundFloat(rot[2]);

        float temp = v.y;
        v.y = -v.z;
        v.z = temp;
        v.x *= -1;

        vRotation[i] = v;
    }

    currentObject->vRotation.push_back(vRotation[0]);
    currentObject->vRotDegree.push_back(vRotDegree[0]);

    int currentKey = 1;
    for (int i = 1; i <= (numberOfFrames + 1); i++) {
        if (currentKey < currentObject->rotationFrames) {
            int currentFrameNum = vFrameNumber[currentKey];
            int previousFrameNum = vFrameNumber[currentKey - 1];
            float degree = vRotDegree[currentKey];
            float rotDegree = degree / (currentFrameNum - previousFrameNum);

            currentObject->vRotation.push_back(vRotation[currentKey]);
            currentObject->vRotDegree.push_back(rotDegree);

            if (vFrameNumber[currentKey] <= i)
                currentKey++;
        } else {
            currentObject->vRotation.push_back(vRotation[currentKey - 1]);
            currentObject->vRotDegree.push_back(0.0f);
        }
    }
}

// Ścieżka skali obiektu (skala XYZ na klatkę kluczową).
void Model3ds::readKeyFrameScales(tChunk* previousChunk) {
    short frameNumber = 0, ignore = 0;
    long lunknown = 0;

    readChunkBytes(previousChunk, &ignore, sizeof(short));
    readChunkBytes(previousChunk, &ignore, sizeof(short));
    readChunkBytes(previousChunk, &ignore, sizeof(short));
    readChunkBytes(previousChunk, &ignore, sizeof(short));
    readChunkBytes(previousChunk, &ignore, sizeof(short));

    readChunkBytes(previousChunk, &(currentObject->scaleFrames), sizeof(short));
    readChunkBytes(previousChunk, &ignore, sizeof(short));

    for (int i = 0; i <= (numberOfFrames + 1); i++) {
        currentObject->vScale.push_back(Vec3());
        if (i < currentObject->scaleFrames) {
            readChunkBytes(previousChunk, &frameNumber, sizeof(short));
            readChunkBytes(previousChunk, &lunknown, sizeof(long));

            float s[3];
            readChunkBytes(previousChunk, s, sizeof(float) * 3);

            Vec3 v;
            v.x = s[0];
            v.y = s[2];
            v.z = s[1];
            currentObject->vScale[i] = v;
        } else {
            currentObject->vScale[i] = currentObject->vScale[currentObject->scaleFrames - 1];
        }
    }
}

// Sekcja animacji (keyframer): węzły hierarchii (nazwa obiektu, rodzic, punkt obrotu - pivot) i ich ścieżki
// położenia, obrotu i skali. Instancje (ten sam obiekt użyty kilka razy) tworzą kopie obiektu.
void Model3ds::processNextKeyFrameChunk(tChunk* previousChunk) {
    auto chunkStorage = std::make_unique<tChunk>();
    int buffer[50000] = {0};
    char strKeyFrameObject[50] = {0};
    char instanceName[50] = {0};
    currentChunk = chunkStorage.get();

    while (previousChunk->bytesRead < previousChunk->length) {
        readChunk(currentChunk);

        switch (currentChunk->ID) {
        case KEYFRAME_HEADER: {
            short revisionLevel;
            readChunkBytes(currentChunk, &revisionLevel, 2);
            char _3dsFileName[13] = {0};
            readChunkString(currentChunk, _3dsFileName);
            _3dsFileName[12] = '\0';
            long animationLength;
            readChunkBytes(currentChunk, &animationLength, 4);
            break;
        }

        case KEYFRAME_MESH_INFO:
            currentObject = nullptr;
            keyNodeID = 65535;
            vParentIndex.push_back(65535);
            parentNode = nullptr;
            keyGroupToggle = 0;
            linkedObjectToggle = 0;
            nodeHash.push_back(keyNodeID);
            keyNumberOfNodes++;
            processNextKeyFrameChunk(currentChunk);

            if (currentObject)
                currentObject->m_NodeID = keyNodeID;
            if (keyNodeID != 65535)
                vParentIndex[keyNodeID] = parentIndex;
            if (currentObject)
                currentObject->m_ParentNode = parentNode;
            if (currentObject) {
                currentObject->m_GroupToggle = keyGroupToggle;
                currentObject->m_LinkedObjectToggle = linkedObjectToggle;
            }
            break;

        case KEYFRAME_NODEID:
            readChunkBytes(currentChunk, &keyNodeID, 2);
            break;

        case KEYFRAME_OBJECT_NAME: {
            readChunkString(currentChunk, strKeyFrameObject);
            setCurrentObject(strKeyFrameObject);
            readChunkBytes(currentChunk, &buffer, 2);
            readChunkBytes(currentChunk, &buffer, 2);
            readChunkBytes(currentChunk, &parentIndex, 2);
            break;
        }

        case KEYFRAME_INSTANCE_NAME:
            readChunkString(currentChunk, instanceName);
            createInstanceObject(instanceName);
            break;

        case KEYFRAME_START_AND_END:
            readChunkBytes(currentChunk, &(numberOfFrames), 4);
            readChunkBytes(currentChunk, &(numberOfFrames), 4);
            break;

        case KEYFRAME_PIVOT:
            readChunkBytes(currentChunk, &(currentObject->vPivot), sizeof(Vec3));
            {
                float temp = currentObject->vPivot.y;
                currentObject->vPivot.y = currentObject->vPivot.z;
                currentObject->vPivot.z = -temp;
            }
            break;

        case KEYFRAME_POSITION_TRACK_TAG:
            readKeyFramePositions(currentChunk);
            break;

        case KEYFRAME_ROTATION_TRACK_TAG:
            readKeyFrameRotations(currentChunk);
            break;

        case KEYFRAME_SCALE_TRACK_TAG:
            readKeyFrameScales(currentChunk);
            break;

        case KEYFRAME_BOUNDBOX:
        case KEYFRAME_CURTIME:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;

        default:
            readChunkBytes(currentChunk, buffer, currentChunk->length - currentChunk->bytesRead);
            break;
        }

        previousChunk->bytesRead += currentChunk->bytesRead;
    }

    currentChunk = previousChunk;
}

// Łączy obiekty w hierarchię wg numerów węzłów z sekcji animacji (dziecko -> rodzic).
void Model3ds::applyTrackHierarchy() {
    for (int i = 0; i < keyNumberOfNodes; i++) {
        if (nodeHash[i] >= objectList.size()) continue;
        t3DObject* pObject = objectList[nodeHash[i]].get();
        if (pObject->m_NodeID == 65535)
            continue;

        for (int j = i + 1; j < keyNumberOfNodes; j++) {
            if (nodeHash[j] >= objectList.size()) continue;
            t3DObject* cObject = objectList[nodeHash[j]].get();
            if (pObject->m_NodeID != vParentIndex[cObject->m_NodeID])
                continue;

            cObject->m_ParentNode = pObject;

            if (!pObject->m_GroupToggle) {
                if (!cObject->m_GroupToggle) {
                    pObject->m_LinkedObjectToggle = true;
                    cObject->m_LinkedObjectToggle = true;
                }
            }
        }
    }

    for (int i = 0; i < keyNumberOfNodes; i++) {
        if (nodeHash[i] >= objectList.size()) continue;
        t3DObject* pObject = objectList[nodeHash[i]].get();
        if (pObject->m_GroupToggle || pObject->m_LinkedObjectToggle)
            continue;

        for (int k = 0; k < pObject->numOfVerts; k++) {
            Vec3 offset = pObject->vPosition[0] + pObject->vPivot;
            pObject->pVerts[k] = pObject->pVerts[k] - offset;
        }
    }
}

// Obiekt, którego dotyczą następne chunki animacji - szukany po nazwie.
void Model3ds::setCurrentObject(char* strObjectName) {
    if (!strObjectName) {
        currentObject = nullptr;
        return;
    }

    if (strcmp(strObjectName, "$$$DUMMY") == 0) {
        createGroupObject();
        return;
    }

    for (int i = 0; i < numOfObjects; i++) {
        if (objectList[i]->strName == strObjectName) {
            currentObject = objectList[i].get();
            nodeHash[keyNumberOfNodes - 1] = i;
            return;
        }
    }

    LOG_WARN("[Model3ds] nieznany obiekt: {}", strObjectName);
    currentObject = nullptr;
}

// Pusty obiekt-grupa (węzeł hierarchii bez siatki, tylko transformacja).
void Model3ds::createGroupObject() {
    numOfObjects++;
    objectList.push_back(std::make_unique<t3DObject>());
    auto* newObject = objectList.back().get();

    newObject->numOfVerts = 0;
    newObject->numOfFaces = 0;
    newObject->strName = "$$$DUMMY";

    currentObject = newObject;
    keyGroupToggle = true;
    nodeHash[keyNumberOfNodes - 1] = numOfObjects - 1;
}

// Kopia obiektu pod nazwą instancji (ten sam kształt w innym miejscu sceny).
void Model3ds::createInstanceObject(char* InstanceName) {
    if (keyGroupToggle) {
        currentObject->strName = InstanceName;
        return;
    }

    numOfObjects++;
    objectList.push_back(std::make_unique<t3DObject>());
    auto* newObject = objectList.back().get();

    if (currentObject) {
        newObject->numOfVerts = currentObject->numOfVerts;
        if (currentObject->numOfVerts != 0) {
            newObject->pVerts = currentObject->pVerts;
        }

        newObject->numOfFaces = currentObject->numOfFaces;
        if (currentObject->numOfFaces != 0) {
            newObject->pFaces = currentObject->pFaces;
        }
    }

    currentObject = newObject;
    currentObject->strName = InstanceName;
    keyGroupToggle = false;
    nodeHash[keyNumberOfNodes - 1] = numOfObjects - 1;
}

// Normalne wierzchołków: normalna każdej ściany (iloczyn wektorowy krawędzi), potem dla wierzchołka średnia normalnych
// ścian, do których należy - gładkie cieniowanie.
void Model3ds::computeNormals(t3DObject* object) {
    if (!object || object->numOfFaces <= 0)
        return;

    std::vector<Vec3> pTempNormals(object->numOfFaces);
    object->pNormals.assign(object->numOfVerts, Vec3{});

    for (int i = 0; i < object->numOfFaces; i++) {
        Vec3 vPoly[3];
        vPoly[0] = object->pVerts[object->pFaces[i].vertIndex[0]];
        vPoly[1] = object->pVerts[object->pFaces[i].vertIndex[1]];
        vPoly[2] = object->pVerts[object->pFaces[i].vertIndex[2]];

        Vec3 vVector1 = vPoly[0] - vPoly[2];
        Vec3 vVector2 = vPoly[2] - vPoly[1];
        Vec3 vNormal = cross(vVector1, vVector2);
        pTempNormals[i] = vNormal;
    }

    for (int i = 0; i < object->numOfVerts; i++) {
        Vec3 vSum{0, 0, 0};
        int shared = 0;

        for (int j = 0; j < object->numOfFaces; j++) {
            if (object->pFaces[j].vertIndex[0] == i ||
                object->pFaces[j].vertIndex[1] == i ||
                object->pFaces[j].vertIndex[2] == i) {
                vSum = vSum + pTempNormals[j];
                shared++;
            }
        }

        if (shared > 0) {
            float inv = -1.0f / shared;
            object->pNormals[i] = vSum * inv;
            object->pNormals[i] = normalize(object->pNormals[i]);
        }
    }

}

} // namespace engine3d
