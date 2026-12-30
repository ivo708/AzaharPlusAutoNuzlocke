#include "poke_export.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>
#include <windows.h>

#include <nlohmann/json.hpp>
#include "common/logging/log.h"
#include "core/core.h"
#include "core/global.h"
#include "core/memory.h"
#include "loader/ncch.h"
#include "poke_capture.h"
#include "poke_reader.h"

PkFullData g_partyData[PARTY_SIZE];
BattleSlotData g_battleData[PARTY_SIZE];
PkFullData g_wildData[MAX_WILDS];
int pokemonCarried;
int g_totalBattles;

using namespace Memory;

namespace {

MemorySystem& Mem() {
    return Core::Global<Core::System>().Memory();
}

[[maybe_unused]]
std::vector<uint8_t> XorBytes(const std::vector<uint8_t>& data, const std::string& key) {
    std::vector<uint8_t> output(data.size());
    size_t keyLen = key.size();

    for (size_t i = 0; i < data.size(); ++i) {
        output[i] = data[i] ^ static_cast<uint8_t>(key[i % keyLen]);
    }

    return output;
}

inline uint16_t ReadLE16(const uint8_t* b, std::size_t off) {
    return static_cast<uint16_t>(b[off] | (b[off + 1] << 8));
}

inline void WriteLE16(uint8_t* b, std::size_t off, uint16_t v) {
    b[off] = static_cast<uint8_t>(v & 0xFF);
    b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

inline uint32_t ReadLE32(const uint8_t* b, std::size_t off) {
    return static_cast<uint32_t>(b[off] | (b[off + 1] << 8) | (b[off + 2] << 16) |
                                 (b[off + 3] << 24));
}

inline void WriteLE32(uint8_t* b, std::size_t off, uint32_t v) {
    b[off] = static_cast<uint8_t>(v & 0xFF);
    b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    b[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    b[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

// Función de descifrado PK
static bool DecryptPkInPlace(std::vector<uint8_t>& buf, std::size_t size, bool is_party) {
    if (size < 232)
        return false;

    constexpr std::size_t PKM_ENCRYPTED_START = 0x08;
    constexpr std::size_t PKM_MAIN_ENCRYPTED_SIZE = 224;
    constexpr std::size_t PKM_BLOCK_SIZE = 56;
    constexpr std::array<std::array<int, 4>, 24> BLOCK_ORDERS = {
        {{{0, 1, 2, 3}}, {{0, 1, 3, 2}}, {{0, 2, 1, 3}}, {{0, 2, 3, 1}}, {{0, 3, 1, 2}},
         {{0, 3, 2, 1}}, {{1, 0, 2, 3}}, {{1, 0, 3, 2}}, {{1, 2, 0, 3}}, {{1, 2, 3, 0}},
         {{1, 3, 0, 2}}, {{1, 3, 2, 0}}, {{2, 0, 1, 3}}, {{2, 0, 3, 1}}, {{2, 1, 0, 3}},
         {{2, 1, 3, 0}}, {{2, 3, 0, 1}}, {{2, 3, 1, 0}}, {{3, 0, 1, 2}}, {{3, 0, 2, 1}},
         {{3, 1, 0, 2}}, {{3, 1, 2, 0}}, {{3, 2, 0, 1}}, {{3, 2, 1, 0}}}};
    constexpr uint32_t LCG_A = 0x41C64E6Du;
    constexpr uint32_t LCG_C = 0x6073u;
    auto ReadLE16_local = [](const uint8_t* b, std::size_t off) -> uint16_t {
        return static_cast<uint16_t>(b[off] | (b[off + 1] << 8));
    };
    auto WriteLE16_local = [](uint8_t* b, std::size_t off, uint16_t v) {
        b[off] = static_cast<uint8_t>(v & 0xFF);
        b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    };

    auto LCG_next_u16 = [](uint32_t& state) -> uint16_t {
        state = state * LCG_A + LCG_C;
        return static_cast<uint16_t>((state >> 16) & 0xFFFF);
    };

    uint32_t enc_key = ReadLE32(buf.data(), 0);
    uint32_t lcg_state = enc_key;

    // IMPORTANTE: solo desencriptamos el MAIN (0x08..0xE7 = 224 bytes). Los Battle Stats
    // los trata CryptBattleStats, que reinicia el LCG desde el encryption constant.
    std::size_t bytes_to_decrypt = PKM_MAIN_ENCRYPTED_SIZE;
    for (std::size_t off = PKM_ENCRYPTED_START; off < PKM_ENCRYPTED_START + bytes_to_decrypt;
         off += 2) {
        if (off + 1 >= size)
            break;
        uint16_t w = ReadLE16_local(buf.data(), off);
        w ^= LCG_next_u16(lcg_state);
        WriteLE16_local(buf.data(), off, w);
    }

    // Deshacer el "block shuffle" sobre el MAIN (como antes)
    if (size >= PKM_ENCRYPTED_START + PKM_MAIN_ENCRYPTED_SIZE) {
        uint32_t shift = ((enc_key & 0x3E000u) >> 13) % 24u;
        std::array<uint8_t, PKM_MAIN_ENCRYPTED_SIZE> encrypted_main;
        std::memcpy(encrypted_main.data(), buf.data() + PKM_ENCRYPTED_START,
                    PKM_MAIN_ENCRYPTED_SIZE);
        std::array<uint8_t, PKM_MAIN_ENCRYPTED_SIZE> unshuffled_main;

        const auto& order = BLOCK_ORDERS[shift];
        for (int j = 0; j < 4; j++) {
            int found_index = -1;
            for (int k = 0; k < 4; k++) {
                if (order[k] == j) {
                    found_index = k;
                    break;
                }
            }
            if (found_index < 0)
                return false;
            std::memcpy(unshuffled_main.data() + j * PKM_BLOCK_SIZE,
                        encrypted_main.data() + found_index * PKM_BLOCK_SIZE, PKM_BLOCK_SIZE);
        }
        std::memcpy(buf.data() + PKM_ENCRYPTED_START, unshuffled_main.data(),
                    PKM_MAIN_ENCRYPTED_SIZE);
    }

    return true;
}

// Funcion de encriptado para el blank
static bool EncryptPkInPlace(std::vector<uint8_t>& buf, std::size_t size, bool is_party) {
    // Validación de tamaño (party o box)
    const std::size_t PKM_MAIN_ENCRYPTED_SIZE = 224;
    const std::size_t PKM_ENCRYPTED_START = 0x08;
    const std::size_t PKM_BLOCK_SIZE = 56;
    if ((is_party && size < PKM_PARTY_SIZE) || (!is_party && size < PKM_BOX_SIZE))
        return false;

    // Tabla de orden de bloques (idéntica a la usada en DecryptPkInPlace)
    constexpr std::array<std::array<int, 4>, 24> BLOCK_ORDERS = {
        {{{0, 1, 2, 3}}, {{0, 1, 3, 2}}, {{0, 2, 1, 3}}, {{0, 2, 3, 1}}, {{0, 3, 1, 2}},
         {{0, 3, 2, 1}}, {{1, 0, 2, 3}}, {{1, 0, 3, 2}}, {{1, 2, 0, 3}}, {{1, 2, 3, 0}},
         {{1, 3, 0, 2}}, {{1, 3, 2, 0}}, {{2, 0, 1, 3}}, {{2, 0, 3, 1}}, {{2, 1, 0, 3}},
         {{2, 1, 3, 0}}, {{2, 3, 0, 1}}, {{2, 3, 1, 0}}, {{3, 0, 1, 2}}, {{3, 0, 2, 1}},
         {{3, 1, 0, 2}}, {{3, 1, 2, 0}}, {{3, 2, 0, 1}}, {{3, 2, 1, 0}}}};
    constexpr uint32_t LCG_A = 0x41C64E6Du;
    constexpr uint32_t LCG_C = 0x6073u;

    // --- 1) Recalcular checksum sobre bytes EN CLARO (0x08..0x08+224-1) y escribirlo ---
    uint16_t checksum = 0;
    for (std::size_t off = PKM_ENCRYPTED_START; off < PKM_ENCRYPTED_START + PKM_MAIN_ENCRYPTED_SIZE;
         off += 2) {
        checksum = static_cast<uint16_t>(checksum + ReadLE16(buf.data(), off));
    }
    WriteLE16(buf.data(), 0x06, checksum);

    // --- 2) Preparar arrays para shuffle ---
    std::array<uint8_t, PKM_MAIN_ENCRYPTED_SIZE> main_clear;
    std::memcpy(main_clear.data(), buf.data() + PKM_ENCRYPTED_START, PKM_MAIN_ENCRYPTED_SIZE);

    // Determinar shift a partir del Encryption Key (offset 0x00..0x03)
    uint32_t enc_key = ReadLE32(buf.data(), 0x00);
    uint32_t shift = ((enc_key & 0x3E000u) >> 13) % 24u;
    const auto& order = BLOCK_ORDERS[shift];

    // Construir la versión "shuffled" (la que luego será XOR-eada)
    std::array<uint8_t, PKM_MAIN_ENCRYPTED_SIZE> main_shuffled;
    for (int k = 0; k < 4; ++k) {
        // main_shuffled[k] = main_clear[ order[k] ]
        std::memcpy(main_shuffled.data() + k * PKM_BLOCK_SIZE,
                    main_clear.data() + order[k] * PKM_BLOCK_SIZE, PKM_BLOCK_SIZE);
    }

    // Copiar el main shuffled AL BUFFER (antes del XOR)
    std::memcpy(buf.data() + PKM_ENCRYPTED_START, main_shuffled.data(), PKM_MAIN_ENCRYPTED_SIZE);

    // --- 3) XOR (LCG) sobre la parte principal (ya shuffleada) ---
    uint32_t state = enc_key;
    auto next_u16 = [&]() -> uint16_t {
        state = state * LCG_A + LCG_C;
        return static_cast<uint16_t>((state >> 16) & 0xFFFF);
    };

    for (std::size_t off = PKM_ENCRYPTED_START; off < PKM_ENCRYPTED_START + PKM_MAIN_ENCRYPTED_SIZE;
         off += 2) {
        if (off + 1 >= size)
            break;
        uint16_t w = ReadLE16(buf.data(), off);
        w ^= next_u16();
        WriteLE16(buf.data(), off, w);
    }
    return true;
}

namespace fs = std::filesystem;
static nlohmann::json readJson(const fs::path& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        throw std::runtime_error("No se pudo abrir el archivo: " + filepath.string());
    }
    nlohmann::json j;
    file >> j;
    return j;
}

[[maybe_unused]]
static int getExperienceForLevel(const fs::path& pokemonPath, const fs::path& curvesPath,
                                 int pokemon, int level) {
    fs::path pokemonFile = pokemonPath / (std::to_string(pokemon) + ".json");
    nlohmann::json pokemonData = readJson(pokemonFile);
    int growthRateId = pokemonData["growth_rate_id"];
    fs::path curveFile = curvesPath / (std::to_string(growthRateId) + ".json");
    nlohmann::json curveData = readJson(curveFile);
    for (auto& lvl : curveData["levels"]) {
        if (lvl["level"] == level) {
            return lvl["experience"];
        }
    }
    throw std::runtime_error("Nivel no encontrado en la curva: " + std::to_string(level));
}

// ------------------  BORRADO PENDIENTE Y TRANSICIÓN DE BATALLA ------------------
// Variables estáticas para gestionar transición
static bool g_wasInBattle = false;
static std::array<bool, PARTY_SIZE> g_pending_delete = {false, false, false, false, false, false};

constexpr uint16_t SHEDINJA_SPECIES = 292;

// Entrada de la watchlist: PID vigilado + racha de checks buenos consecutivos.
struct ShedinjaWatchEntry {
    uint32_t pid;
    int good_checks;
};

// PIDs de Pokémon que ya se intentaron convertir en Shedinja. Se revisan en cada
// ciclo de ExportParty por si la escritura no llegó a cuajar en RAM.
static std::vector<ShedinjaWatchEntry> g_shedinja_watch;

// Checks buenos consecutivos necesarios para dar por confirmada la conversión.
constexpr int SHEDINJA_REQUIRED_GOOD_CHECKS = 3;

static void WatchAddPid(uint32_t pid) {
    if (pid == 0)
        return;
    auto it = std::find_if(g_shedinja_watch.begin(), g_shedinja_watch.end(),
                           [pid](const ShedinjaWatchEntry& e) { return e.pid == pid; });
    if (it == g_shedinja_watch.end()) {
        g_shedinja_watch.push_back({pid, 0});
        LOG_INFO(HW_Memory, "poke_export: PID {} anadido a la watchlist de Shedinja", pid);
    }
}

constexpr int MAX_WRITE_ATTEMPTS = 6;

// Escribe un bloque (de tamaño STRIDE) en addr y verifica leyendo de vuelta; reintenta hasta
// MAX_WRITE_ATTEMPTS. Devuelve true si la memoria coincide exactamente con 'data' después de la(s)
// escritura(s).
static bool WriteBlockStrideWithVerify(VAddr addr, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> verify(data.size());
    for (int attempt = 0; attempt < MAX_WRITE_ATTEMPTS; ++attempt) {
        Mem().WriteBlock(addr, data.data(), data.size());
        Mem().ReadBlock(addr, verify.data(), verify.size());
        if (memcmp(verify.data(), data.data(), data.size()) == 0) {
            return true;
        }
        LOG_DEBUG(HW_Memory, "poke_export: WriteBlockStrideWithVerify intento {} fallo en 0x{:X}",
                  attempt, addr);
        // Pequeña pausa entre intentos
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // Log detallado del error
    LOG_ERROR(HW_Memory,
              "poke_export: FALLA CRITICA - No se pudo escribir en 0x{:X} despues de {} intentos",
              addr, MAX_WRITE_ATTEMPTS);
    return false;
}

// Cifrado/descifrado de los Battle Stats (0xE8..0x103). El LCG se siembra con el
// encryption constant y NO continúa desde el bloque principal.
static bool CryptBattleStats(std::vector<uint8_t>& buf, std::size_t size, bool is_party) {
    if (size < PKM_PARTY_SIZE || !is_party)
        return false;

    constexpr uint32_t LCG_A = 0x41C64E6Du;
    constexpr uint32_t LCG_C = 0x6073u;

    uint32_t state = ReadLE32(buf.data(), 0x00);

    auto next_u16 = [&]() -> uint16_t {
        state = state * LCG_A + LCG_C;
        return static_cast<uint16_t>((state >> 16) & 0xFFFF);
    };

    for (std::size_t off = 0xE8; off < 0x104; off += 2) {
        if (off + 1 >= size)
            break;
        uint16_t w = ReadLE16(buf.data(), off);
        w ^= next_u16();
        WriteLE16(buf.data(), off, w);
    }

    return true;
}

static uint16_t CalcMainChecksum(const std::vector<uint8_t>& pk) {
    uint16_t chk = 0;
    for (std::size_t off = 0x08; off < 0x08 + 224; off += 2)
        chk = static_cast<uint16_t>(chk + ReadLE16(pk.data(), off));
    return chk;
}

// Recibe un buffer YA DESCIFRADO. Si devuelve false, no se debe escribir nada.
static bool IsPkmSane(const std::vector<uint8_t>& pk) {
    if (pk.size() < PKM_BOX_SIZE)
        return false;

    if (ReadLE16(pk.data(), 0x58) != 0 || ReadLE16(pk.data(), 0xC8) != 0)
        return false;

    if (ReadLE16(pk.data(), 0x04) != 0)
        return false;

    if (ReadLE16(pk.data(), 0x06) != CalcMainChecksum(pk))
        return false;

    const uint16_t sp = ReadLE16(pk.data(), 0x08);
    if (sp == 0 || sp > MAX_SPECIES)
        return false;

    if ((ReadLE32(pk.data(), 0x74) >> 30) & 1u)
        return false;

    return true;
}

template <typename Mutator>
static bool SafeRewritePk(VAddr slot_addr, Mutator mutate) {
    std::vector<uint8_t> raw_a(PKM_PARTY_SIZE), raw_b(PKM_PARTY_SIZE);

    Mem().ReadBlock(slot_addr, raw_a.data(), raw_a.size());
    Mem().ReadBlock(slot_addr, raw_b.data(), raw_b.size());
    if (std::memcmp(raw_a.data(), raw_b.data(), raw_a.size()) != 0) {
        LOG_DEBUG(HW_Memory, "poke_export: slot 0x{:X} inestable, se omite", slot_addr);
        return false;
    }

    std::vector<uint8_t> pk = raw_a;
    if (!DecryptPkInPlace(pk, pk.size(), true))
        return false;
    if (!CryptBattleStats(pk, pk.size(), true))
        return false;
    if (!IsPkmSane(pk)) {
        LOG_WARNING(HW_Memory, "poke_export: slot 0x{:X} no pasa validacion, no se escribe",
                    slot_addr);
        return false;
    }

    mutate(pk);

    WriteLE16(pk.data(), 0x06, CalcMainChecksum(pk));
    if (!IsPkmSane(pk))
        return false;

    if (!CryptBattleStats(pk, pk.size(), true))
        return false;
    if (!EncryptPkInPlace(pk, pk.size(), true))
        return false;

    Mem().WriteBlock(slot_addr, pk.data(), pk.size());

    std::vector<uint8_t> back(PKM_PARTY_SIZE);
    Mem().ReadBlock(slot_addr, back.data(), back.size());
    if (std::memcmp(back.data(), pk.data(), pk.size()) == 0)
        return true;

    std::vector<uint8_t> check = back;
    if (DecryptPkInPlace(check, check.size(), true) &&
        CryptBattleStats(check, check.size(), true) && IsPkmSane(check)) {
        LOG_INFO(HW_Memory, "poke_export: el juego reescribio 0x{:X}, se respeta", slot_addr);
        return false;
    }

    LOG_ERROR(HW_Memory, "poke_export: 0x{:X} quedo corrupto, restaurando original", slot_addr);
    Mem().WriteBlock(slot_addr, raw_a.data(), raw_a.size());
    return false;
}

bool ReadPkSlot(int party_slot, PkFullData* outPk, bool isWild) {
    if (!outPk || party_slot < 0 || party_slot >= PARTY_SIZE)
        return false;

    std::vector<uint8_t> buf(PKM_PARTY_SIZE);
    VAddr slot_addr = 0x0;
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        if (isWild) {
            slot_addr = WILD_ORAS + static_cast<VAddr>(party_slot * POKEMON_SLOT_STRIDE);
        } else {
            slot_addr = PARTY_ORAS + static_cast<VAddr>(party_slot * POKEMON_SLOT_STRIDE);
        }
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        if (isWild) {
            slot_addr = WILD_USUM + static_cast<VAddr>(party_slot * POKEMON_SLOT_STRIDE);
        } else {
            slot_addr = PARTY_USUM + static_cast<VAddr>(party_slot * POKEMON_SLOT_STRIDE);
        }
    }

    Mem().ReadBlock(slot_addr, buf.data(), buf.size());

    if (!DecryptPkInPlace(buf, buf.size(), true))
        return false;

    // PID
    outPk->pid = ReadLE32(buf.data(), 0x18);

    // Species, item, ability, experience
    outPk->species = ReadLE16(buf.data(), 0x08);
    outPk->item = ReadLE16(buf.data(), 0x0A);
    outPk->ability = buf[0x14];
    outPk->experience = ReadLE32(buf.data(), 0x10);

    // Lugar donde se conoció/capturó
    outPk->metLocation = buf[0xDB];

    // Movimientos y PP
    outPk->moves[0] = ReadLE16(buf.data(), 0x5A);
    outPk->moves[1] = ReadLE16(buf.data(), 0x5C);
    outPk->moves[2] = ReadLE16(buf.data(), 0x5E);
    outPk->moves[3] = ReadLE16(buf.data(), 0x60);

    outPk->currentPP[0] = buf[0x62];
    outPk->currentPP[1] = buf[0x63];
    outPk->currentPP[2] = buf[0x64];
    outPk->currentPP[3] = buf[0x65];

    // Leer OT ID y OT Secret ID
    uint16_t OT_TID = 0;
    uint16_t OT_SID = 0;
    // Calcular si es shiny
    uint16_t pidHigh = outPk->pid >> 16;
    uint16_t pidLow = outPk->pid & 0xFFFF;

    if (ReadLE16(buf.data(), 0x08) != 0) {
        if (isWild) {
            // Para salvajes: usar TID/SID del jugador real
            if (PokeExport::GetCurrentTitle() == "ORAS") {
                Mem().ReadBlock(TID_ORAS_V14, &OT_TID, sizeof(uint16_t));
                Mem().ReadBlock(SID_ORAS_V14, &OT_SID, sizeof(uint16_t));
            } else if (PokeExport::GetCurrentTitle() == "USUM") {
                Mem().ReadBlock(TID_USUM, &OT_TID, sizeof(uint16_t));
                Mem().ReadBlock(SID_USUM, &OT_SID, sizeof(uint16_t));
            }
        } else {
            OT_TID = ReadLE16(buf.data(), 0x0C);
            OT_SID = ReadLE16(buf.data(), 0x0E);
        }

        outPk->isShiny = ((OT_TID ^ OT_SID ^ pidHigh ^ pidLow) < 16);
    } else {
        outPk->isShiny = false;
    }

    return true;
}

static uint16_t ReadBattleHPFromSlot(int slot) {

    if (slot < 0 || slot >= PARTY_SIZE)
        return 0xFFFFu;

    uint16_t hp = 0xFFFFu;
    VAddr addr = 0x0;

    if (PokeExport::isBattleTrainer()) {
        if (PokeExport::GetCurrentTitle() == "ORAS") {
            addr = BATTLE_HP_SLOT_TRAINER_ORAS + slot * BATTLE_HP_SLOT_STRIDE_ORAS;
        } else if (PokeExport::GetCurrentTitle() == "USUM") {
            addr = BATTLE_HP_SLOT_TRAINER_USUM + slot * BATTLE_HP_SLOT_STRIDE_USUM;
        }
    } else {
        if (PokeExport::GetCurrentTitle() == "ORAS") {
            addr = BATTLE_HP_SLOT_WILD_ORAS + slot * BATTLE_HP_SLOT_STRIDE_ORAS;
        } else if (PokeExport::GetCurrentTitle() == "USUM") {
            addr = BATTLE_HP_SLOT_WILD_USUM + slot * BATTLE_HP_SLOT_STRIDE_USUM;
        }
    }

    Mem().ReadBlock(addr, reinterpret_cast<uint8_t*>(&hp), sizeof(hp));
    return hp;
}

// Leer un bloque de la memoria de batalla para la ranura 'slot' (usa la direccion detectada)
void ReadBattleSlot(int slot, BattleSlotData* outData) {
    VAddr addr = 0x0;

    if (PokeExport::isBattleTrainer()) {
        if (PokeExport::GetCurrentTitle() == "ORAS") {
            addr = BATTLE_HP_SLOT_TRAINER_ORAS + slot * BATTLE_HP_SLOT_STRIDE_ORAS;
        } else if (PokeExport::GetCurrentTitle() == "USUM") {
            addr = BATTLE_HP_SLOT_TRAINER_USUM + slot * BATTLE_HP_SLOT_STRIDE_USUM;
        }
    } else {
        if (PokeExport::GetCurrentTitle() == "ORAS") {
            addr = BATTLE_HP_SLOT_WILD_ORAS + slot * BATTLE_HP_SLOT_STRIDE_ORAS;
        } else if (PokeExport::GetCurrentTitle() == "USUM") {
            addr = BATTLE_HP_SLOT_WILD_USUM + slot * BATTLE_HP_SLOT_STRIDE_USUM;
        }
    }

    if (PokeExport::GetCurrentTitle() == "ORAS") {

        // Leer ability (2 bytes)
        uint16_t ability;
        Mem().ReadBlock(addr + 0x006, reinterpret_cast<uint8_t*>(&ability), sizeof(ability));
        outData->ability = ability;

        // Leer species (2 bytes)
        uint16_t species;
        Mem().ReadBlock(addr + 0x0E4, reinterpret_cast<uint8_t*>(&species), sizeof(species));
        outData->species = species;
        // Leer item (2 bytes)
        uint16_t item;
        Mem().ReadBlock(addr + 0x002, reinterpret_cast<uint8_t*>(&item), sizeof(item));
        outData->item = item;

        // Leer movimientos (1 byte cada uno)
        VAddr moveOffsets[4] = {0x106, 0x114, 0x122, 0x130};
        VAddr ppOffsets[4] = {0x108, 0x116, 0x124, 0x132};
        for (int i = 0; i < 4; ++i) {
            uint8_t move = 0, pp = 0;
            Mem().ReadBlock(addr + moveOffsets[i], &move, 1);
            Mem().ReadBlock(addr + ppOffsets[i], &pp, 1);
            outData->moveIDs[i] = move;
            outData->movePP[i] = pp;
        }

    } else if (PokeExport::GetCurrentTitle() == "USUM") {

        // Leer ability (2 bytes)
        uint16_t ability;
        Mem().ReadBlock(addr + 0x006, reinterpret_cast<uint8_t*>(&ability), sizeof(ability));
        outData->ability = ability;

        // Leer species (2 bytes)
        uint16_t species;
        Mem().ReadBlock(addr + 0x1C8, reinterpret_cast<uint8_t*>(&species), sizeof(species));
        outData->species = species;

        // Leer item (2 bytes)  --TO DO--
        uint16_t item;
        Mem().ReadBlock(addr + 0x002, reinterpret_cast<uint8_t*>(&item), sizeof(item));
        outData->item = item;

        // Leer movimientos (1 byte cada uno)
        constexpr VAddr kMovesBase = 0x1EC;
        constexpr VAddr kMoveStride = 0x0E;

        for (int i = 0; i < 4; ++i) {
            const VAddr slotMove = addr + kMovesBase + i * kMoveStride;

            uint8_t raw[4] = {};
            Mem().ReadBlock(slotMove, raw, sizeof(raw)); // moveID(2) + pp(1) + maxPP(1)

            outData->moveIDs[i] = static_cast<uint16_t>(raw[0] | (raw[1] << 8)); // little-endian
            outData->movePP[i] = raw[2];
        }
    }
}

bool MatchBattleSlotToPk(const BattleSlotData& b, const PkFullData& p, int party_slot,
                         int battle_slot) {
    // Comparar especie, objeto y habilidad
    if (b.species != p.species) {
        LOG_INFO(HW_Memory, "poke_export: No han coincidido en species party {} con battle {}",
                 party_slot, battle_slot);
        return false;
    }
    /* if (b.item != p.item) {
        LOG_INFO(HW_Memory, "poke_export: No han coincidido en item party {} con battle {}",
                 party_slot, battle_slot);
        return false;
    }*/
    if (b.ability != p.ability) {
        LOG_INFO(HW_Memory, "poke_export: No han coincidido en ability party {} con battle {}",
                 party_slot, battle_slot);
        return false;
    }
    // Comparar movimientos y PP actuales
    /* for (int i = 0; i < 4; ++i) {

        if (b.moveIDs[i] != p.moves[i] || b.movePP[i] != p.currentPP[i]) {
            LOG_INFO(HW_Memory,
                     "poke_export: No han coincidido en movimientos party {} con battle {}\n "
                     "moveIDs{}: {}-{} movePPs{}: {}-{}",
                     party_slot, battle_slot, i, b.moveIDs[i], p.moves[i], i, b.movePP[i],
                     p.currentPP[i]);
            return false;
        }
    }*/

    LOG_INFO(HW_Memory, "poke_export: MATCH ENCONTRADO party {} con battle {}", party_slot,
             battle_slot);
    return true;
}

// Función de conversión manual (DEBE DEFINIRSE ANTES DE USARSE)
static bool ConvertToDeadShedinjaInPlaceManual(std::vector<uint8_t>& pkm_data, std::size_t size,
                                               bool is_party) {
    if (size < PKM_PARTY_SIZE)
        return false;

    // Primero desencriptamos la parte principal
    if (!DecryptPkInPlace(pkm_data, size, is_party)) {
        LOG_ERROR(HW_Memory, "poke_export: Error desencriptando PK principal");
        return false;
    }

    // Luego desencriptamos los Battle Stats por separado
    if (!CryptBattleStats(pkm_data, size, is_party)) {
        LOG_ERROR(HW_Memory, "poke_export: Error desencriptando Battle Stats");
        return false;
    }

    // Log para debug - ver datos antes de la conversión
    uint16_t original_species = ReadLE16(pkm_data.data(), OFF_SPECIES);
    uint32_t original_exp = ReadLE32(pkm_data.data(), 0x10);
    uint8_t original_level = pkm_data[0xEC];
    uint16_t original_max_hp = ReadLE16(pkm_data.data(), 0xF2);

    LOG_DEBUG(HW_Memory, "poke_export: Antes - Especie: {}, Exp: {}, Nivel: {}, MaxHP: {}",
              original_species, original_exp, original_level, original_max_hp);

    // === MODIFICAR PARTE PRINCIPAL ===

    // Cambiar PID a 1
    WriteLE32(pkm_data.data(), OFF_PID, 1);

    // Cambiar especie a Shedinja (292)
    WriteLE16(pkm_data.data(), OFF_SPECIES, 292);

    // Habilidad TRUANT (54) - la habilidad de Slaking/Slakoth
    pkm_data[0x14] = 54; // Ability = 54 (Truant)
    pkm_data[0x15] = 1;  // Ability Number = 1

    // EXPERIENCIA A 0 (offset 0x10, 4 bytes)
    WriteLE32(pkm_data.data(), 0x10, 0);

    // Eliminar TODOS los movimientos
    WriteLE16(pkm_data.data(), 0x5A, 0); // Move 1 ID
    WriteLE16(pkm_data.data(), 0x5C, 0); // Move 2 ID
    WriteLE16(pkm_data.data(), 0x5E, 0); // Move 3 ID
    WriteLE16(pkm_data.data(), 0x60, 0); // Move 4 ID

    // PP de movimientos a 0
    pkm_data[0x62] = 0; // Move 1 PP
    pkm_data[0x63] = 0; // Move 2 PP
    pkm_data[0x64] = 0; // Move 3 PP
    pkm_data[0x65] = 0; // Move 4 PP

    // PP Ups a 0
    pkm_data[0x66] = 0;

    // Eliminar movimientos de relearn
    WriteLE16(pkm_data.data(), 0x6A, 0); // Relearn Move 1
    WriteLE16(pkm_data.data(), 0x6C, 0); // Relearn Move 2
    WriteLE16(pkm_data.data(), 0x6E, 0); // Relearn Move 3
    WriteLE16(pkm_data.data(), 0x70, 0); // Relearn Move 4

    // Cambiar nickname a "SHEDINJA"
    std::array<uint8_t, 12> shedinja_name = {0x8C, 0x87, 0x84, 0x83, 0x92, 0x8C,
                                             0x8D, 0x80, 0x00, 0x00, 0x00, 0x00};
    std::copy(shedinja_name.begin(), shedinja_name.end(), pkm_data.begin() + 0x40);

    // OT Name a "AZAHAR"
    std::array<uint8_t, 12> ot_name = {0x80, 0x99, 0x80, 0x87, 0x80, 0x8A,
                                       0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    std::copy(ot_name.begin(), ot_name.end(), pkm_data.begin() + 0xB0);

    // Asegurar que el Pokémon se muestre como genderless
    pkm_data[0x1D] = 0x04; // Gender: genderless (bit 2)

    // Forma alterna a 0
    pkm_data[0x1D] &= 0xF8;

    // Fateful encounter a 0
    pkm_data[0x1D] &= 0xFE;

    // EVs a 0
    for (int i = 0x1E; i <= 0x23; i++) {
        pkm_data[i] = 0;
    }

    // Contest stats a 0
    for (int i = 0x24; i <= 0x29; i++) {
        pkm_data[i] = 0;
    }

    // Pokéball - Poké Ball (0x01)
    pkm_data[0xDC] = 0x01;

    // Met location - Route 7 (0x7C)
    WriteLE16(pkm_data.data(), OFF_METLOCATION, 0x7C);

    // Encounter level 1
    pkm_data[0xDD] = 0x01; // Level 1, OT Female flag = 0

    // IVs - todos 0
    WriteLE32(pkm_data.data(), 0x74, 0);

    // Nature - Hardy (0x00)
    pkm_data[0x1C] = 0x00;

    // Friendship a 0
    pkm_data[0xCA] = 0;

    // === MODIFICAR BATTLE STATS ===

    // NIVEL 1 - Battle Stats section (offset 0xEC)
    pkm_data[0xEC] = 1;

    // HP actual a 0 (muerto) - Battle Stats section (offset 0xF0)
    WriteLE16(pkm_data.data(), OFF_CURRENT_HP, 0);

    // HP máximo a 1 - Battle Stats section (offset 0xF2)
    WriteLE16(pkm_data.data(), 0xF2, 1);

    // También actualizar los stats de batalla restantes para consistencia
    WriteLE16(pkm_data.data(), 0xF4, 1); // Attack
    WriteLE16(pkm_data.data(), 0xF6, 1); // Defense
    WriteLE16(pkm_data.data(), 0xF8, 1); // Speed
    WriteLE16(pkm_data.data(), 0xFA, 1); // Special Attack
    WriteLE16(pkm_data.data(), 0xFC, 1); // Special Defense

    // Recalcular checksum (SOLO para la parte principal 0x08-0xE7)
    uint16_t checksum = CalcMainChecksum(pkm_data);
    WriteLE16(pkm_data.data(), 0x06, checksum);

    LOG_DEBUG(HW_Memory, "poke_export: Checksum recalculado: {}", checksum);

    // Primero encriptar la parte principal
    if (!EncryptPkInPlace(pkm_data, size, is_party)) {
        LOG_ERROR(HW_Memory, "poke_export: Error encriptando parte principal");
        return false;
    }

    // Luego encriptar los Battle Stats por separado
    if (!CryptBattleStats(pkm_data, size, is_party)) {
        LOG_ERROR(HW_Memory, "poke_export: Error encriptando Battle Stats");
        return false;
    }

    LOG_DEBUG(HW_Memory, "poke_export: Conversión manual completada");
    return true;
}

// Función para cargar Shedinja desde archivo
static std::vector<uint8_t> LoadShedinjaFromFile(const std::filesystem::path& base_path) {
    const std::string shedinja_name =
        PokeExport::GetCurrentTitle() == "ORAS" ? "shd.pk6" : "shd.pk7";
    std::filesystem::path shedinja_path = base_path / shedinja_name;
    std::ifstream file(shedinja_path, std::ios::binary);

    if (!file.is_open()) {
        LOG_ERROR(HW_Memory, "poke_export: No se pudo abrir el archivo {} en {}",
                  shedinja_name, shedinja_path.string());
        return {};
    }

    // Leer todo el contenido del archivo
    std::vector<uint8_t> shedinja_data;
    file.seekg(0, std::ios::end);
    std::streamsize file_size = file.tellg();
    file.seekg(0, std::ios::beg);

    shedinja_data.resize(file_size);
    if (!file.read(reinterpret_cast<char*>(shedinja_data.data()), file_size)) {
        LOG_ERROR(HW_Memory, "poke_export: Error leyendo el archivo {}", shedinja_name);
        return {};
    }

    LOG_INFO(HW_Memory, "poke_export: Shedinja cargado desde archivo, tamaño: {} bytes",
             shedinja_data.size());

    return shedinja_data;
}

// Función para preparar Shedinja desde archivo
static bool PrepareShedinjaFromFile(std::vector<uint8_t>& pkm_data, std::size_t size, bool is_party,
                                    const std::filesystem::path& base_path) {
    if (size < PKM_PARTY_SIZE)
        return false;

    // Cargar Shedinja desde archivo
    std::vector<uint8_t> shedinja_data = LoadShedinjaFromFile(base_path);
    if (shedinja_data.empty()) {
        LOG_ERROR(HW_Memory, "poke_export: No se pudo cargar Shedinja desde archivo");
        return false;
    }

    // Verificar que el archivo tenga un tamaño válido
    if (shedinja_data.size() != PKM_PARTY_SIZE && shedinja_data.size() != PKM_BOX_SIZE) {
        LOG_ERROR(HW_Memory, "poke_export: Tamaño de archivo Shedinja inválido: {} bytes",
                  shedinja_data.size());
        return false;
    }

    // Si el archivo es de box y necesitamos party, usar conversión manual
    if (shedinja_data.size() == PKM_BOX_SIZE && is_party) {
        LOG_INFO(HW_Memory,
                 "poke_export: Archivo de box detectado, usando conversión manual para party");
        return ConvertToDeadShedinjaInPlaceManual(pkm_data, size, is_party);
    }

    // Copiar los datos del Shedinja DESENCRIPTADO directamente
    if (pkm_data.size() != shedinja_data.size()) {
        pkm_data.resize(shedinja_data.size());
    }
    std::memcpy(pkm_data.data(), shedinja_data.data(), shedinja_data.size());

    // === MODIFICAR SOLO LOS CAMPOS ESENCIALES EN DATOS DESENCRIPTADOS ===

    // Battle Stats - estos son críticos
    if (is_party) {
        pkm_data[0xEC] = 1;                  // Nivel 1
        WriteLE16(pkm_data.data(), 0xF0, 0); // HP actual 0 (muerto)
        WriteLE16(pkm_data.data(), 0xF2, 1); // HP máximo 1

        // Stats de batalla básicos
        WriteLE16(pkm_data.data(), 0xF4, 1); // Ataque
        WriteLE16(pkm_data.data(), 0xF6, 1); // Defensa
        WriteLE16(pkm_data.data(), 0xF8, 1); // Velocidad
        WriteLE16(pkm_data.data(), 0xFA, 1); // Ataque Especial
        WriteLE16(pkm_data.data(), 0xFC, 1); // Defensa Especial
    }

    // Campos principales esenciales
    WriteLE16(pkm_data.data(), OFF_SPECIES, 292); // Especie Shedinja
    pkm_data[0x14] = 54;                          // Habilidad Truant
    pkm_data[0x15] = 1;                           // Ability Number

    // Eliminar movimientos
    WriteLE16(pkm_data.data(), 0x5A, 0); // Move 1
    WriteLE16(pkm_data.data(), 0x5C, 0); // Move 2
    WriteLE16(pkm_data.data(), 0x5E, 0); // Move 3
    WriteLE16(pkm_data.data(), 0x60, 0); // Move 4

    // PP de movimientos a 0
    pkm_data[0x62] = 0;
    pkm_data[0x63] = 0;
    pkm_data[0x64] = 0;
    pkm_data[0x65] = 0;

    // Recalcular checksum (SOLO para la parte principal 0x08-0xE7)
    WriteLE16(pkm_data.data(), 0x06, CalcMainChecksum(pkm_data));

    // El .pk7 viene EN CLARO: hay que cifrarlo antes de escribirlo en RAM.
    const bool file_is_party = (pkm_data.size() >= PKM_PARTY_SIZE);

    if (!EncryptPkInPlace(pkm_data, pkm_data.size(), file_is_party)) {
        LOG_ERROR(HW_Memory, "poke_export: Error encriptando Shedinja de archivo");
        return false;
    }
    if (file_is_party && !CryptBattleStats(pkm_data, pkm_data.size(), true)) {
        LOG_ERROR(HW_Memory, "poke_export: Error encriptando Battle Stats del Shedinja");
        return false;
    }

    LOG_DEBUG(HW_Memory, "poke_export: Shedinja preparado y cifrado desde archivo");
    return true;
}

// Función principal - VERSIÓN QUE USA ARCHIVO
static bool ConvertToDeadShedinjaInPlace(std::vector<uint8_t>& pkm_data, std::size_t size,
                                         bool is_party, const std::filesystem::path& base_path) {
    // Copia del buffer cifrado tal cual salió de RAM. Si PrepareShedinjaFromFile
    // falla a mitad, pkm_data queda descifrado y el fallback lo descifraría otra vez.
    const std::vector<uint8_t> original = pkm_data;

    // --- NUEVO: leer el item ANTES de que se pise, sobre una copia descartable ---
    uint16_t original_item = 0;
    {
        std::vector<uint8_t> tmp_for_item = original;
        if (DecryptPkInPlace(tmp_for_item, tmp_for_item.size(), is_party)) {
            original_item = ReadLE16(tmp_for_item.data(), 0x0A);
        }
    }

    bool ok = false;
    if (PrepareShedinjaFromFile(pkm_data, size, is_party, base_path)) {
        LOG_INFO(HW_Memory, "poke_export: Shedinja inyectado desde archivo exitosamente");
        ok = true;
    } else {
        pkm_data = original;
        LOG_INFO(HW_Memory, "poke_export: Falló inyección desde archivo, usando conversión manual");
        ok = ConvertToDeadShedinjaInPlaceManual(pkm_data, size, is_party);
    }

    // --- NUEVO: reinsertar el item original en el resultado final ---
    if (ok) {
        const bool result_is_party = (pkm_data.size() >= PKM_PARTY_SIZE);
        if (DecryptPkInPlace(pkm_data, pkm_data.size(), result_is_party)) {
            WriteLE16(pkm_data.data(), 0x0A, original_item);

            WriteLE16(pkm_data.data(), 0x06, CalcMainChecksum(pkm_data));

            if (!EncryptPkInPlace(pkm_data, pkm_data.size(), result_is_party)) {
                LOG_ERROR(HW_Memory, "poke_export: Error re-encriptando tras reinsertar item");
                ok = false;
            }
        } else {
            LOG_ERROR(HW_Memory, "poke_export: No se pudo descifrar para reinsertar item original");
        }
    }

    return ok;
}

// Exporta datos de toda la party a party.txt
[[maybe_unused]]
void ExportPartyDataTxt(const std::string& out_dir) {
    // Crear directorio si no existe
    std::filesystem::create_directories(out_dir);

    // Construir path del archivo
    std::filesystem::path file_path = std::filesystem::path(out_dir) / "party.txt";

    std::ofstream fout(file_path);
    if (!fout.is_open()) {
        LOG_ERROR(HW_Memory, "No se pudo abrir archivo {}", file_path.string());
        return;
    }
    fout << "===JUEGO: " << PokeExport::GetCurrentTitle() << "===\n";

    for (int slot = 0; slot < PARTY_SIZE; ++slot) {
        const PkFullData& pk6 = g_partyData[slot];

        fout << "===SLOT " << slot << "===\n";
        fout << "PID: " << pk6.pid << "\n";
        fout << "Species: " << pk6.species << "\n";
        fout << "MetLocation: " << static_cast<int>(pk6.metLocation) << "\n";
        fout << "Item: " << pk6.item << "\n";
        fout << "Ability: " << static_cast<int>(pk6.ability) << "\n";

        fout << "Moves: ";
        for (int i = 0; i < 4; ++i) {
            fout << pk6.moves[i];
            if (i < 3)
                fout << ", ";
        }
        fout << "\n";

        fout << "Current PP: ";
        for (int i = 0; i < 4; ++i) {
            fout << static_cast<int>(pk6.currentPP[i]);
            if (i < 3)
                fout << ", ";
        }
        fout << "\n";

        fout << "isShiny: " << std::boolalpha << pk6.isShiny << "\n ";

        fout << "\n\n";
    }

    fout.close();
    LOG_INFO(HW_Memory, "Exportacion de party completa -> {}", file_path.string());
}

// Exporta datos de toda la party a party.txt
[[maybe_unused]]
void ExportWildDataTxt(const std::string& out_dir) {
    // Crear directorio si no existe
    std::filesystem::create_directories(out_dir);

    // Construir path del archivo
    std::filesystem::path file_path = std::filesystem::path(out_dir) / "wild.txt";

    std::ofstream fout(file_path);
    if (!fout.is_open()) {
        LOG_ERROR(HW_Memory, "No se pudo abrir archivo {}", file_path.string());
        return;
    }
    fout << "===JUEGO: " << PokeExport::GetCurrentTitle() << "===\n";

    for (int slot = 0; slot < MAX_WILDS; ++slot) {
        const PkFullData& pk6 = g_wildData[slot];

        fout << "===SLOT " << slot << "===\n";
        fout << "PID: " << pk6.pid << "\n";
        fout << "Species: " << pk6.species << "\n";
        fout << "MetLocation: " << static_cast<int>(pk6.metLocation) << "\n";
        fout << "Item: " << pk6.item << "\n";
        fout << "Ability: " << static_cast<int>(pk6.ability) << "\n";

        fout << "Moves: ";
        for (int i = 0; i < 4; ++i) {
            fout << pk6.moves[i];
            if (i < 3)
                fout << ", ";
        }
        fout << "\n";

        fout << "Current PP: ";
        for (int i = 0; i < 4; ++i) {
            fout << static_cast<int>(pk6.currentPP[i]);
            if (i < 3)
                fout << ", ";
        }
        fout << "\n";

        fout << "isShiny: " << std::boolalpha << pk6.isShiny << "\n ";

        fout << "\n\n";
    }

    fout.close();
    LOG_INFO(HW_Memory, "Exportacion de wild completa -> {}", file_path.string());
}

[[maybe_unused]]
void ExportSlotMemoryTxt(const std::string& out_dir) {
    // Crear directorio si no existe
    std::filesystem::create_directories(out_dir);

    // Construir path del archivo
    std::filesystem::path file_path = std::filesystem::path(out_dir) / "slot1Memory.txt";

    std::ofstream fout(file_path, std::ios::binary);
    if (!fout.is_open()) {
        LOG_ERROR(HW_Memory, "No se pudo abrir archivo {}", file_path.string());
        return;
    }

    VAddr slot_addr = 0x0;
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        slot_addr = PARTY_ORAS;
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        slot_addr = PARTY_USUM;
    }
    std::vector<uint8_t> data(PKM_PARTY_SIZE);
    Mem().ReadBlock(slot_addr, data.data(), data.size());
    fout.write(reinterpret_cast<const char*>(data.data()), data.size());

    fout.close();
    LOG_INFO(HW_Memory, "Exportación de party completa -> {}", file_path.string());
}

[[maybe_unused]]
void ExportSlotAddressTxt(const std::string& out_dir) {
    std::filesystem::create_directories(out_dir);

    std::filesystem::path file_path = std::filesystem::path(out_dir) / "slot1Address.txt";

    std::ofstream fout(file_path);
    if (!fout.is_open()) {
        LOG_ERROR(HW_Memory, "No se pudo abrir archivo {}", file_path.string());
        return;
    }
    // Patrón exacto a buscar
    const uint8_t pattern[] = {0x42, 0x54, 0xA2, 0x4F, 0x00, 0x00, 0x31, 0xF9,
                               0x58, 0xAA, 0x08, 0x6F, 0x51, 0xFA, 0xD1, 0x58};
    constexpr size_t pattern_size = sizeof(pattern);

    // Regiones FCRAM a escanear
    const std::vector<std::pair<VAddr, VAddr>> search_regions = {
        {LINEAR_HEAP_VADDR, LINEAR_HEAP_VADDR_END},
        {NEW_LINEAR_HEAP_VADDR, NEW_LINEAR_HEAP_VADDR_END},
        {0x08000000u, 0x09000000u},
        {0x08100000u, 0x08200000u},
        {0x08C00000u, 0x08D00000u}};

    constexpr size_t CHUNK_SIZE = 0x10000; // 64 KB

    std::vector<uint8_t> buffer(CHUNK_SIZE + pattern_size);

    bool found = false;
    VAddr found_addr = 0;

    for (const auto& region : search_regions) {
        VAddr region_start = region.first;
        VAddr region_end = region.second;

        for (VAddr addr = region_start; addr + CHUNK_SIZE <= region_end; addr += CHUNK_SIZE) {
            // Leer bloque
            Mem().ReadBlock(addr, buffer.data(), CHUNK_SIZE);

            // Buscar patrón
            for (size_t i = 0; i <= CHUNK_SIZE; ++i) {
                if (std::memcmp(buffer.data() + i, pattern, pattern_size) == 0) {
                    found = true;
                    found_addr = addr + i;
                    fout << "Patrón encontrado en dirección: 0x" << std::hex << found_addr << '\n';

                    break;
                }
            }
            // Conservar tail para patrones que cruzan bloques
            std::memmove(buffer.data(), buffer.data() + CHUNK_SIZE, pattern_size);
        }
    }

    // Resultado
    if (found) {
        fout << "Patrón encontrado en dirección: 0x" << std::hex << found_addr << '\n';

        LOG_INFO(HW_Memory, "Patrón encontrado en FCRAM en 0x{:X}", found_addr);
    } else {
        fout << "Patrón no encontrado\n";
        LOG_ERROR(HW_Memory, "Patrón no encontrado en regiones FCRAM");
    }
}

// Exporta los datos de un Battle Slot a un archivo txt
[[maybe_unused]]
void ExportBattleSlotDataTxt(const std::filesystem::path& out_dir) {
    if (!PokeExport::isBattle())
        return;
    std::filesystem::create_directories(out_dir);
    std::filesystem::path file_path = out_dir / ("battle_slots.txt");

    std::ofstream fout(file_path);
    if (!fout.is_open()) {
        LOG_ERROR(HW_Memory, "No se pudo abrir archivo {}", file_path.string());
        return;
    }

    for (int battleSlot = 0; battleSlot < PARTY_SIZE; battleSlot++) {

        BattleSlotData slotData{};
        ReadBattleSlot(battleSlot, &slotData);

        fout << "===BATTLE SLOT " << battleSlot << "===\n";
        fout << "Species: " << slotData.species << "\n";
        fout << "CurrentHP: " << ReadBattleHPFromSlot(battleSlot) << "\n";
        fout << "Item: " << slotData.item << "\n";
        fout << "Ability: " << slotData.ability << "\n";

        fout << "Moves: ";
        for (int i = 0; i < 4; ++i) {
            fout << static_cast<int>(slotData.moveIDs[i]);
            if (i < 3)
                fout << ", ";
        }
        fout << "\n";

        fout << "Current PP: ";
        for (int i = 0; i < 4; ++i) {
            fout << static_cast<int>(slotData.movePP[i]);
            if (i < 3)
                fout << ", ";
        }
        fout << "\n\n";
    }
    fout.close();
    LOG_INFO(HW_Memory, "Exportación de battle slots-> {}", file_path.string());
}

// Devuelve: -1 = fallo al convertir el buffer, 0 = convertido pero la escritura no verificó,
//            1 = convertido y escrito correctamente.
static int ConvertPartySlotToShedinja(int party_slot, const std::filesystem::path& base_path) {
    if (party_slot < 0 || party_slot >= PARTY_SIZE)
        return -1;

    VAddr party_base = 0x0;
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        party_base = PARTY_ORAS;
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        party_base = PARTY_USUM;
    } else {
        return -1;
    }

    VAddr slot_addr = party_base + static_cast<VAddr>(party_slot * POKEMON_SLOT_STRIDE);
    std::vector<uint8_t> pkm_data(PKM_PARTY_SIZE);
    Mem().ReadBlock(slot_addr, pkm_data.data(), pkm_data.size());

    if (!ConvertToDeadShedinjaInPlace(pkm_data, pkm_data.size(), true, base_path))
        return -1;

    return WriteBlockStrideWithVerify(slot_addr, pkm_data) ? 1 : 0;
}

static void DeleteFaintedPokemon(const std::filesystem::path& base_path) {

    if (pokemonCarried == 0) {
        return;
    }

    for (int i = 0; i < PARTY_SIZE; ++i) {
        if (g_pending_delete[i]) {
            LOG_INFO(HW_Memory, "poke_export: SLOT {} PENDING DELETE ", i);
        }
    }

    int converted_count = 0;

    for (int battle_slot = 0; battle_slot < pokemonCarried; battle_slot++) {
        if (!g_pending_delete[battle_slot])
            continue;
        // Comparar con los Pokémon en party
        for (int party_slot = 0; party_slot < pokemonCarried; party_slot++) {

            if (MatchBattleSlotToPk(g_battleData[battle_slot], g_partyData[party_slot], party_slot,
                                    battle_slot)) {
                LOG_INFO(HW_Memory, "poke_export: Convirtiendo slot {} muerto", party_slot);

                const uint32_t pid_to_convert = g_partyData[party_slot].pid;
                const uint16_t species_before_convert = g_partyData[party_slot].species;

                LOG_INFO(HW_Memory, "poke_export: Especie en slot {} antes de convertir: {}",
                         party_slot, species_before_convert);

                if (species_before_convert == SHEDINJA_SPECIES) {
                    LOG_INFO(HW_Memory,
                             "poke_export: Slot {} ya es Shedinja, se omite la conversion y no "
                             "se penaliza",
                             party_slot);
                    break;
                }

                // Se registra el PID ANTES de convertir: si la conversion no cuaja en RAM,
                // el fallback lo detectara en el siguiente ciclo de ExportParty.
                WatchAddPid(pid_to_convert);

                const int result = ConvertPartySlotToShedinja(party_slot, base_path);
                if (result >= 0) {
                    LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria deleteFaintedPokemon");
                    converted_count++;
                    PokeReader::takePoints(PokeExport::GetCurrentTitle() == "ORAS"
                                               ? PUNTOS_POR_MUERTE_ORAS
                                               : PUNTOS_POR_MUERTE_USUM);
                    if (result == 1) {
                        PokeReader::addMuerte();
                        LOG_INFO(HW_Memory, "poke_export: Slot {} convertido exitosamente",
                                 party_slot);
                    } else {
                        LOG_INFO(HW_Memory, "poke_export: Slot {} conversion fallida", party_slot);
                    }
                }
                break; // Pokemon convertido
            }
        }
    }
    if (converted_count >= pokemonCarried) {
        PokeReader::takePoints(PUNTOS_POR_WIPE);
        LOG_INFO(HW_Memory, "poke_export: QUITANDO PUNTOS POR WIPE");
    }

    g_pending_delete = {false, false, false, false, false, false};
    LOG_INFO(HW_Memory, "poke_export: OnBattleEnded - {} Pokemon convertidos a Shedinja",
             converted_count);
}

// Fallback: revisa los PIDs registrados. Solo se limpia un PID de la lista tras
// SHEDINJA_REQUIRED_GOOD_CHECKS checks buenos consecutivos; cualquier check malo resetea la racha.
static void RetryPendingShedinjaConversions(const std::filesystem::path& base_path) {
    if (g_shedinja_watch.empty())
        return;
    if (PokeExport::isBattle())
        return;

    // Lectura fresca: g_partyData puede estar desactualizado tras una conversion de este ciclo.
    PkFullData current[PARTY_SIZE]{};
    for (int i = 0; i < PARTY_SIZE; ++i) {
        ReadPkSlot(i, &current[i], false);
    }

    std::vector<ShedinjaWatchEntry> still_pending;

    for (auto entry : g_shedinja_watch) {
        const uint32_t pid = entry.pid;
        int slot = -1;
        for (int i = 0; i < PARTY_SIZE; ++i) {
            if (current[i].pid == pid && current[i].pid != 0) {
                slot = i;
                break;
            }
        }

        bool good_this_check = false;

        if (slot < 0) {
            LOG_INFO(HW_Memory, "poke_export: PID {} ya no esta en el equipo, check {}/{}", pid,
                     entry.good_checks + 1, SHEDINJA_REQUIRED_GOOD_CHECKS);
            good_this_check = true;
        } else if (current[slot].species == SHEDINJA_SPECIES) {
            LOG_INFO(HW_Memory, "poke_export: PID {} ya es Shedinja en slot {}, check {}/{}", pid,
                     slot, entry.good_checks + 1, SHEDINJA_REQUIRED_GOOD_CHECKS);
            good_this_check = true;
        } else {
            LOG_WARNING(HW_Memory,
                        "poke_export: FALLBACK - PID {} (slot {}, species {}) no se convirtio, "
                        "reintentando",
                        pid, slot, current[slot].species);

            const int result = ConvertPartySlotToShedinja(slot, base_path);
            if (result == 1) {
                PkFullData check{};
                if (ReadPkSlot(slot, &check, false) &&
                    (check.pid != pid || check.species == SHEDINJA_SPECIES)) {
                    LOG_INFO(HW_Memory, "poke_export: FALLBACK - PID {} convertido, check {}/{}",
                             pid, entry.good_checks + 1, SHEDINJA_REQUIRED_GOOD_CHECKS);
                    good_this_check = true;
                }
            }
        }

        if (good_this_check) {
            entry.good_checks++;
            if (entry.good_checks < SHEDINJA_REQUIRED_GOOD_CHECKS) {
                still_pending.push_back(entry);
            } else {
                LOG_INFO(HW_Memory, "poke_export: PID {} confirmado tras {} checks, se limpia", pid,
                         SHEDINJA_REQUIRED_GOOD_CHECKS);
            }
            continue;
        }

        // Check fallido: se resetea la racha de checks buenos.
        entry.good_checks = 0;
        LOG_ERROR(HW_Memory, "poke_export: FALLBACK - PID {} sigue pendiente", pid);
        still_pending.push_back(entry);
    }

    g_shedinja_watch.swap(still_pending);

    // Refrescar la cache global tras posibles reescrituras.
    for (int i = 0; i < PARTY_SIZE; ++i) {
        ReadPkSlot(i, &g_partyData[i], false);
    }
}

[[maybe_unused]]
static int getCurrentLevelCap() {
    PokeReader::getPointsFile();
    std::vector<int> medallas = PokeReader::pointsFile["medallas"].get<std::vector<int>>();
    int countMedallas = 0;
    for (int medalla : medallas) {
        if (medalla != 0) {
            countMedallas++;
        }
    }

    if (PokeExport::GetCurrentTitle() == "ORAS") {
        return LEVEL_CAPS_ORAS[countMedallas];
    }

    int altomando = std::min(2, PokeReader::pointsFile["altomando"].get<int>());

    return LEVEL_CAPS_USUM[countMedallas + altomando];
}

[[maybe_unused]]
static void LevelCapAdjustment() {
    if (PokeExport::isBattle()) {
        return;
    }
    char buf[MAX_PATH];
    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::filesystem::path exeDir(buf);
    exeDir = exeDir.parent_path();
    fs::path pokemonGrowths = exeDir / "user" / "rtp" / "GrowthRates" / "pokemon";
    fs::path levelCurves = exeDir / "user" / "rtp" / "GrowthRates" / "curves";

    int currentLevelCap = getCurrentLevelCap();
    // int currentLevelCap = 100;
    if (currentLevelCap == 100) {
        return;
    }
    for (int party_slot = 0; party_slot < PARTY_SIZE; party_slot++) {

        const auto species = g_partyData[party_slot].species;
        if (species == 0 || species > MAX_SPECIES) {
            continue;
        }

        int experienceMax =
            getExperienceForLevel(pokemonGrowths, levelCurves, species, currentLevelCap);
        int experienceMaxPlus =
            getExperienceForLevel(pokemonGrowths, levelCurves, species, currentLevelCap + 1);

        LOG_INFO(HW_Memory, "poke_export: Comparando: (Actual: {}, Max: {}, MaxPlus: {})",
                 g_partyData[party_slot].experience, experienceMax, experienceMaxPlus);

        // int experienceMax = 100;
        if (g_partyData[party_slot].experience > static_cast<uint32_t>(experienceMax)) {

            //+1lvl quitar caramelos
            if (g_partyData[party_slot].experience >= static_cast<uint32_t>(experienceMaxPlus)) {
                LOG_INFO(HW_Memory, "poke_export: ELIMINANDO CARAMELORAROS slot {}", party_slot);

                PokemonCapture::RemoveCandies();
            }

            LOG_INFO(HW_Memory, "poke_export: LevelCapAdjustment al pokemon {} ", party_slot);

            VAddr slot_addr = 0x0;
            if (PokeExport::GetCurrentTitle() == "ORAS") {
                slot_addr = PARTY_ORAS + static_cast<VAddr>(party_slot * POKEMON_SLOT_STRIDE);
            } else if (PokeExport::GetCurrentTitle() == "USUM") {
                slot_addr = PARTY_USUM + static_cast<VAddr>(party_slot * POKEMON_SLOT_STRIDE);
            } else {
                continue;
            }

            LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria levelCapAdjustment");

            const bool written = SafeRewritePk(slot_addr, [&](std::vector<uint8_t>& pk) {
                if (ReadLE16(pk.data(), 0x08) != species)
                    return;
                WriteLE32(pk.data(), 0x10, static_cast<uint32_t>(experienceMax));
                pk[0xEC] = static_cast<uint8_t>(currentLevelCap);
            });

            if (!written) {
                LOG_ERROR(HW_Memory, "poke_export: LevelCap - fallo escribiendo slot {}",
                          party_slot);
            }
        }
    }
}


// OnBattleEnded
static void OnBattleEnded(const std::filesystem::path& base_path) {
    LOG_INFO(HW_Memory, "poke_export: OnBattleEnded()");
    PokemonCapture::RestorePokeballs();
    for (int slot = 0; slot < PARTY_SIZE; ++slot) {
        ReadPkSlot(slot, &g_partyData[slot], false);
    }
    LOG_INFO(
        HW_Memory,
        "poke_export: OnBattleEnded convirtiendo slots muertos en Shedinja: {}, {}, {}, {}, {}, {}",
        g_pending_delete[0], g_pending_delete[1], g_pending_delete[2], g_pending_delete[3],
        g_pending_delete[4], g_pending_delete[5]);

    DeleteFaintedPokemon(base_path);
}

static void OnBattleStarted(const std::filesystem::path& base_path) {
    LOG_INFO(HW_Memory, "poke_export: OnBattleStarted()");
    g_pending_delete = {false, false, false, false, false, false};
    PokeExport::ExportWild();
    PokemonCapture::RemovePokeballs();
}

// Comprueba transición batalla -> fuera de batalla y llama a OnBattleEnded si toca.
static void CheckBattleTransition(const std::filesystem::path& base_path) {
    bool isBattleNow = PokeExport::isBattle();

    if (!g_wasInBattle && isBattleNow) {
        OnBattleStarted(base_path);
    }

    if (g_wasInBattle && !isBattleNow) {
        OnBattleEnded(base_path);
    }

    g_wasInBattle = isBattleNow;
}

} // namespace

namespace PokeExport {

std::string GetCurrentTitle() {
    std::string tid = Loader::getProgramId();
    if (tid == "000400000011C400" || tid == "000400000011C500") {
        return "ORAS";
    } else if (tid == "00040000001B5000" || tid == "00040000001B5100") {
        return "USUM";
    } else {
        return "UNKNOWN";
    }
}

bool isBattle() {
    VAddr slot_addr = 0x0;
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        slot_addr = WILD_ORAS;

        std::vector<uint8_t> data(PKM_BOX_SIZE);
        Mem().ReadBlock(slot_addr, data.data(), data.size());
        // intentar desencriptar; si falla asumimos no-battle (función usada solo para detección)
        if (!DecryptPkInPlace(data, data.size(), false))
            return false;

        int passed = 0;

        // 1) Especie válida
        uint16_t species = ReadLE16(data.data(), 0x08);
        if (species != 0 && species < 750)
            ++passed;

        // 2) Nature válido 0..30
        uint8_t nature = data[0x1C];
        if (nature <= 30)
            ++passed;

        // 3) Suma de EVs <= 520
        int ev_sum = 0;
        for (size_t off = 0x1E; off <= 0x23; ++off)
            ev_sum += data[off];
        if (ev_sum <= 520)
            ++passed;

        // 4) Ability number válido 0..5
        uint8_t ability_number = data[0x15];
        if (ability_number <= 5)
            ++passed;

        // 5) Pokéball válido 0..30
        uint8_t pokeball = data[0xDC];
        if (pokeball <= 30)
            ++passed;

        // 6) Original Language válido 1..15
        uint8_t lang = data[0xE3];
        if (lang >= 1 && lang <= 15)
            ++passed;

        // Si pasan 5 tests (suficiente), consideramos que es un slot válido
        return (passed >= 5);

    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        std::vector<u8> data(sizeof(u32));
        Mem().ReadBlock(BATTLE_NUM_USUM, data.data(), data.size());
        u32 value = *reinterpret_cast<u32*>(data.data());
        if (value == 0x40001) {

            // segunda comprobacion para evitar false positives
            for (int i = 0; i < MAX_WILDS; i++) {
                if (!(g_wildData[i].species >= 0 && g_wildData[i].species <= MAX_SPECIES)) {
                    LOG_INFO(HW_Memory,
                             "poke_capture: pokemon salvaje en slot {} invalido con species {}, "
                             "interrumpiendo en isBattle",
                             i, g_wildData[i].species);
                    LOG_INFO(HW_Memory,
                             "poke_capture: Datos del pokemon invalido:\nSpecies: "
                             "{}\nMetLocation:{}\nItem: {}\nAbility: {}\nMoves: {}, {}, {}, "
                             "{}\nPP: {}, {}, {}, {}",
                             g_wildData[i].species, g_wildData[i].metLocation, g_wildData[i].item,
                             g_wildData[i].ability, g_wildData[i].moves[0], g_wildData[i].moves[1],
                             g_wildData[i].moves[2], g_wildData[i].moves[3],
                             g_wildData[i].currentPP[0], g_wildData[i].currentPP[1],
                             g_wildData[i].currentPP[2], g_wildData[i].currentPP[3]);
                    return false;
                }
            }
            return true;
        }
        return false;
    }
}

// Exporta los datos de la party usando g_partyData
bool ExportParty(const std::string& out_dir) {
    LOG_INFO(HW_Memory, "poke_export: ExportParty");

    std::filesystem::create_directories(out_dir);

    // antes para comprobar bien isBattle
    PokeExport::ExportWild();

    bool all_ok = true;
    int pokemonCarriedTmp = 0;
    for (int slot = 0; slot < PARTY_SIZE; ++slot) {
        ReadPkSlot(slot, &g_partyData[slot], false);
        if (g_partyData[slot].pid != 0) {
            pokemonCarriedTmp++;
        }
        if (isBattle()) {
            ReadBattleSlot(slot, &g_battleData[slot]);
        }
    }
    LOG_INFO(HW_Memory, "poke_export: Pokemon Carried {}", pokemonCarriedTmp);
    pokemonCarried = pokemonCarriedTmp;
    LevelCapAdjustment();

    CheckBattleTransition(out_dir);

    RetryPendingShedinjaConversions(out_dir);

    ExportPartyDataTxt(out_dir);
    ExportBattleSlotDataTxt(out_dir);
    ExportWildDataTxt(out_dir);
    return all_ok;
}

void CheckDeadPokemon() {
    if (isBattle()) {
        for (int slot = 0; slot < pokemonCarried; ++slot) {
            uint16_t currenthp = ReadBattleHPFromSlot(slot);
            if (currenthp == 0 && g_partyData[slot].pid != 0 &&
                g_partyData[slot].species <= MAX_SPECIES && g_battleData[slot].species != 0 &&
                g_battleData[slot].species <= MAX_SPECIES) {
                char buf[MAX_PATH];
                GetModuleFileNameA(NULL, buf, MAX_PATH);
                std::filesystem::path exeDir(buf);
                exeDir = exeDir.parent_path();
                std::filesystem::path firstPokeballFlag =
                    exeDir / "user" / "rtp" / "p" / "haspkb.bin";
                if (fs::exists(firstPokeballFlag)) {
                    if (g_pending_delete[slot] == false) {
                        LOG_INFO(HW_Memory,
                                 "poke_export: Marcando pokemon {} en slot {} como PENDING DELETE "
                                 "con vida {}",
                                 g_battleData[slot].species, slot, currenthp);
                    }
                    g_pending_delete[slot] = true;
                }
            }

            //CHECK SI TIENE QUE MORIR POR EVIOLITE
            if (PokeReader::getRol() == "eviolite") {
                if (g_partyData[slot].pid != 0 &&
                    g_partyData[slot].species != SHEDINJA_SPECIES &&
                    evioliteExcludedSpecies.contains(g_partyData[slot].species)) {
                    if (g_pending_delete[slot] == false) {
                        LOG_INFO(HW_Memory,
                                 "poke_export: Marcando pokemon {} en slot {} como PENDING DELETE POR EVIOLITE ADJUSTMENT",
                                 g_battleData[slot].species, slot);
                    }
                    g_pending_delete[slot] = true;
                }
            }

        }
    }
}

// Exporta los datos de los Pokémon salvajes usando g_wildData
bool ExportWild() {
    bool all_ok = true;
    for (int slot = 0; slot < MAX_WILDS; ++slot) {
        ReadPkSlot(slot, &g_wildData[slot], true);
    }
    return all_ok;
}

// Devuelve Species de un slot del PC
int ReadPkPCSlot(int pc_slot) {
    std::vector<uint8_t> buf(PKM_BOX_SIZE);
    VAddr slot_addr = 0x0;
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        slot_addr = PC_ORAS_V14 + static_cast<VAddr>(pc_slot * PKM_BOX_SIZE);
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        slot_addr = PC_USUM + static_cast<VAddr>(pc_slot * PKM_BOX_SIZE);
    }
    Mem().ReadBlock(slot_addr, buf.data(), buf.size());

    if (!DecryptPkInPlace(buf, buf.size(), false))
        return 0;
    uint16_t species = ReadLE16(buf.data(), 0x08);
    return species;
}

// Export mapid
uint16_t ExportMapID() {
    VAddr map_addr = 0x0;
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        map_addr = MAPID_ORAS_V14;
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        map_addr = MAPID_USUM;
    }
    uint8_t buf[2] = {0};
    Mem().ReadBlock(map_addr, buf, 2);
    uint16_t map_id = static_cast<uint16_t>(buf[0] | (buf[1] << 8));
    LOG_INFO(HW_Memory, "export_mapid: {}", map_id);

    if (PokeExport::GetCurrentTitle() == "USUM") {
        map_addr = MAPID_USUM_2;
        uint8_t buf_2[2] = {0};
        Mem().ReadBlock(map_addr, buf_2, 2);
        uint16_t map_id_2 = static_cast<uint16_t>(buf_2[0] | (buf_2[1] << 8));
        LOG_INFO(HW_Memory, "export_mapid secundario: {}", map_id_2);
    }

    return map_id;
}

bool isBattleTrainer() {
    VAddr addr = 0x0;
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        addr = BATTLE_HP_SLOT_WILD_ORAS;
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        addr = BATTLE_HP_SLOT_TRAINER_USUM;
    }
    // Leer ability (2 bytes)
    uint16_t ability;
    Mem().ReadBlock(addr + 0x006, reinterpret_cast<uint8_t*>(&ability), sizeof(ability));

    // Leer species (2 bytes)
    uint16_t species;
    Mem().ReadBlock(addr + 0x0E4, reinterpret_cast<uint8_t*>(&species), sizeof(species));
    return (species == 0 && ability == 0);
}

} // namespace PokeExport