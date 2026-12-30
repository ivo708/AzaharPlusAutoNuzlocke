// =========================
// File: src/core/poke_export.h
// =========================

#pragma once

#include <string>
#include <cstdint>
#include <set>

struct PkFullData {
    uint32_t pid;        // PID
    uint16_t species;    // Especie
    uint8_t metLocation; // Lugar de captura
    uint16_t item;       // Objeto equipado
    uint8_t ability;     // Habilidad
    uint32_t experience; // Experiencia

    uint16_t moves[4];    // IDs de los movimientos
    uint8_t currentPP[4]; // PP actuales

    bool isShiny;
};

struct BattleSlotData {
    uint16_t species;   // 0x0E4
    uint16_t item;      // 0x002
    uint16_t ability;   // 0x006
    uint16_t level;   // 0x008
    uint16_t moveIDs[4]; // 0x104, 0x110, 0x122, 0x12E
    uint8_t movePP[4];  // PP actual de cada movimiento 0x106, 0x112, 0x124, 0x130 (aprox)
};

//MAX ESPECIES DE ESTA GEN
constexpr int MAX_SPECIES = 809;

//VALORES DE PUNTOS
constexpr int PUNTOS_POR_MUERTE_ORAS = 50;
constexpr int PUNTOS_POR_MUERTE_USUM = 25;
constexpr int PUNTOS_POR_WIPE = 100;

// Level caps por medalla 0,1,2,3,4,5,6,7,8,9,10,11,12 y alto mando,alto mando 2, luego sin cap
constexpr int LEVEL_CAPS_SINPORCENTAJE[15] = {12, 16, 20, 22, 24, 28, 33, 35, 44, 49, 55, 55, 60, 70, 100};
constexpr int LEVEL_CAPS_MODODIFICIL[15] = {15, 20, 25, 27, 30, 35, 41, 44, 55, 62, 69, 69, 76, 88, 100};


constexpr int LEVEL_CAPS_ORAS[11] = {15, 18, 23, 31, 33, 39, 50, 51, 65, 87, 100};
constexpr int LEVEL_CAPS_USUM[15] = {14, 20, 24, 26, 29, 34, 40, 42, 54, 59, 66, 67, 73, 85, 100};


const std::set<uint16_t> evioliteExcludedSpecies = {
    3,   6,   9,   12,  15,  18,  20,  22,  24,  26,  28,  31,  34,  36,  38,  40,  45,  47,  49,
    51,  53,  55,  59,  62,  65,  68,  71,  73,  76,  78,  80,  85,  87,  89,  91,  94,  97,  99,
    101, 103, 105, 106, 107, 110, 119, 121, 124, 130, 134, 135, 136, 139, 141, 143, 149, 154, 157,
    160, 162, 164, 166, 168, 169, 171, 178, 181, 182, 184, 185, 186, 189, 192, 195, 196, 197, 199,
    202, 205, 208, 210, 212, 219, 224, 226, 229, 230, 232, 237, 242, 248, 254, 257, 260, 262, 267,
    269, 272, 275, 277, 279, 282, 284, 286, 289, 291, 292, 295, 297, 301, 306, 308, 310, 317, 319,
    321, 323, 326, 330, 332, 334, 340, 342, 344, 346, 348, 350, 354, 358, 362, 365, 367, 368, 373,
    376, 389, 392, 395, 398, 400, 402, 405, 407, 409, 411, 413, 414, 416, 419, 421, 423, 424, 426,
    428, 429, 430, 432, 435, 437, 445, 448, 450, 452, 454, 457, 460, 461, 462, 463, 464, 465, 466,
    467, 468, 469, 470, 471, 472, 473, 474, 475, 476, 477, 478, 490, 497, 500, 503, 505, 508, 510,
    512, 514, 516, 518, 521, 523, 526, 528, 530, 534, 537, 542, 545, 547, 549, 553, 555, 558, 560,
    563, 565, 567, 569, 571, 573, 576, 579, 581, 584, 586, 589, 591, 593, 596, 598, 601, 604, 606,
    609, 612, 614, 617, 620, 623, 628, 630, 635, 637, 652, 655, 658, 660, 663, 666, 668, 671, 673,
    675, 678, 681, 683, 685, 687, 689, 691, 693, 695, 697, 699, 700, 706, 709, 711, 713, 715, 724,
    727, 730, 733, 735, 738, 740, 743, 745, 748, 750, 752, 754, 756, 758, 760, 763, 768, 770, 773,
    784, 791, 792, 804
};


// Party y box
constexpr VAddr PARTY_XY = 0x08CE1CF8u;

constexpr VAddr PARTY_ORAS_V14 = 0x08CFB26Cu;
constexpr VAddr PARTY_ORAS = 0x8cf727cu;
constexpr VAddr PARTY_USUM = 0x33f7fa44;


//No cambia con la 1.4
constexpr VAddr WILD_XY = 0x081FF744u;
constexpr VAddr WILD_ORAS = 0x081FFA6Cu;
constexpr VAddr WILD_USUM = 0x3002f9a0;


constexpr VAddr SOS_USUM = 0x3002f9a0;
constexpr VAddr SOS_INDEX_USUM = 0x300397F0;

constexpr VAddr MAPID_ORAS_V14 = 0x8D3A764u;
constexpr VAddr MAPID_ORAS = 0x8D36774u;
constexpr VAddr MAPID_USUM = 0x32DE324A;
constexpr VAddr MAPID_USUM_2 = 0x32DE3786;


constexpr VAddr PC_ORAS = 0x8C9A144u;
constexpr VAddr PC_ORAS_V14 = 0x08C9E134u;
constexpr VAddr PC_USUM = 0x33015AB0;



constexpr VAddr TID_ORAS = 0x8C7D350u;
constexpr VAddr TID_ORAS_V14 = 0x8C81340u;
constexpr VAddr SID_ORAS = 0x8C7D352u;
constexpr VAddr SID_ORAS_V14 = 0x8C81342u;
constexpr VAddr TID_USUM = 0x33012818; // POR CONFIRMAR
constexpr VAddr SID_USUM = 0x3301281A; // POR CONFIRMAR



constexpr VAddr BATTLE_NUM_USUM = 0x30000158;






constexpr std::size_t PKM_PARTY_SIZE = 260;
constexpr std::size_t PKM_BOX_SIZE = 232;
constexpr std::size_t POKEMON_SLOT_STRIDE = 484;

constexpr int MAX_WILDS = 5;
constexpr int PARTY_SIZE = 6;
constexpr int PC_SIZE_ORAS = (31 * 30);
constexpr int PC_SIZE_USUM = (32 * 30);

// Offsets PK6
constexpr std::size_t OFF_PID = 0x18;
constexpr std::size_t OFF_SPECIES = 0x08;
constexpr std::size_t OFF_METLOCATION = 0xDA;
constexpr std::size_t OFF_CURRENT_HP = 0xF0;




// Memoria de battle HP (detectadas) //No cambia con la 1.4
constexpr VAddr BATTLE_HP_SLOT_WILD_ORAS = 0x8204204;
constexpr VAddr BATTLE_HP_SLOT_WILD_USUM = 0x30002778;

constexpr VAddr BATTLE_HP_SLOT_TRAINER_ORAS = 0x8205D14;
constexpr VAddr BATTLE_HP_SLOT_TRAINER_USUM = 0x8205D14;  //TODO

constexpr uintptr_t BATTLE_HP_SLOT_STRIDE_ORAS = 580;
constexpr uintptr_t BATTLE_HP_SLOT_STRIDE_USUM = 816;

// Array para los Pokémon de la party
extern PkFullData g_partyData[PARTY_SIZE];

// Array para los datos de batalla de los Pokémon de la party
extern BattleSlotData g_battleData[PARTY_SIZE];

// Array para los Pokémon salvajes
extern PkFullData g_wildData[MAX_WILDS];

extern int pokemonCarried;

extern int g_totalBattles;

namespace PokeExport {


std::string GetCurrentTitle();

bool ExportParty(const std::string& out_dir);

void CheckDeadPokemon();

bool ExportWild();

int ReadPkPCSlot(int pc_slot);

uint16_t ExportMapID();

bool isBattleTrainer();

bool isBattle();

} // namespace PokeExport