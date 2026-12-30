#include "poke_memory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <vector>
#include <Windows.h>

#include <thread>
#include <chrono>

#include "common/logging/log.h"
#include "core/core.h"
#include "core/global.h"
#include "core/memory.h"
#include "poke_capture.h"

using namespace Memory;

namespace {
    MemorySystem& Mem() {
        return Core::Global<Core::System>().Memory();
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
} // namespace

namespace PokeMemory {
constexpr VAddr BATTLE_HP_SLOT[6] = {0x30002778, 0x30002AA8, 0, 0, 0, 0};

static std::vector<VAddr> g_hp_address_candidates;
static std::map<VAddr, std::vector<uint16_t>> g_hp_address_history;
static VAddr g_confirmed_hp_address = 0;
static bool g_initial_search_done = false;
static int g_search_count = 0;

void WriteToLogFile(const std::string& text) {
    std::filesystem::path out_path =
        std::filesystem::current_path() / "user" / "rtp" / "logs_export.txt";
    std::filesystem::create_directories(out_path.parent_path());
    std::ofstream logFile(out_path, std::ios::app);
    if (logFile.is_open()) {
        logFile << text << std::endl;
        logFile.flush();
    }
}

bool SearchMemoryValue(uint16_t value, const std::string& description) {
    // Si ya se hizo la búsqueda inicial, solo leer valores actuales
    if (g_initial_search_done) {
        return ReadCurrentHPValuesOnly(description);
    }

    std::string msg =
        "=== BÚSQUEDA INICIAL de " + description + " (" + std::to_string(value) + ") ===";
    WriteToLogFile(msg);
    LOG_INFO(HW_Memory, "poke_export: {}", msg);

    // Realizar búsqueda completa
    auto addresses = SearchMemoryForValue(value, description);

    if (!addresses.empty()) {
        // Guardar candidatos y marcar que ya se hizo la búsqueda inicial
        g_hp_address_candidates = addresses;
        g_initial_search_done = true;

        // Leer valores actuales por primera vez
        ReadCurrentHPValues();

        std::string found_msg = "Búsqueda inicial EXITOSA. " + std::to_string(addresses.size()) +
                                " direcciones encontradas y guardadas.";

        WriteToLogFile(found_msg);
        LOG_INFO(HW_Memory, "poke_export: {}", found_msg);

        // Mostrar direcciones con sus valores actuales
        DisplayCurrentHPValues();

        WriteToLogFile("=== Fin de búsqueda inicial ===");
        return true;
    } else {
        std::string not_found_msg = "No se encontro " + description + " (" + std::to_string(value) +
                                    ") en las regiones buscadas.";

        WriteToLogFile(not_found_msg);
        WriteToLogFile("=== Fin de busqueda inicial ===");
        LOG_WARNING(HW_Memory, "poke_export: {}", not_found_msg);

        return false;
    }
}

bool ReadCurrentHPValuesOnly(const std::string& description) {
    if (g_hp_address_candidates.empty()) {
        std::string msg = "No hay direcciones candidatas. Use SearchMemoryValue primero.";
        WriteToLogFile(msg);
        LOG_WARNING(HW_Memory, "poke_export: {}", msg);
        return false;
    }

    std::string msg =
        "=== LECTURA #" + std::to_string(g_search_count + 1) + " de " + description + " ===";
    WriteToLogFile(msg);
    LOG_INFO(HW_Memory, "poke_export: {}", msg);

    // Solo leer valores actuales
    ReadCurrentHPValues();

    // Mostrar valores actualizados
    DisplayCurrentHPValues();

    WriteToLogFile("=== Fin de lectura ===");
    return true;
}

// Función para buscar un valor específico en TODA la FCRAM
static std::vector<VAddr> SearchMemoryForValue(uint16_t target_value,
                                               const std::string& value_name) {
    std::vector<VAddr> found_addresses;

    std::vector<std::pair<VAddr, VAddr>> search_regions = {
        {LINEAR_HEAP_VADDR, LINEAR_HEAP_VADDR_END},
        {NEW_LINEAR_HEAP_VADDR, NEW_LINEAR_HEAP_VADDR_END},
        {0x08000000u, 0x09000000u},
        {0x08100000u, 0x08200000u},
        {0x08C00000u, 0x08D00000u},
    };

    LOG_INFO(HW_Memory, "poke_export: Buscando {} ({}) en FCRAM...", value_name, target_value);

    constexpr std::size_t BLOCK_SIZE = 4096;
    std::vector<uint8_t> buffer(BLOCK_SIZE);

    uint32_t total_bytes_searched = 0;
    uint32_t blocks_since_yield = 0; // AÑADIDO

    for (const auto& region : search_regions) {
        VAddr start_addr = region.first;
        VAddr end_addr = region.second;

        for (VAddr addr = start_addr; addr < end_addr; addr += BLOCK_SIZE) {
            std::size_t bytes_to_read =
                std::min(BLOCK_SIZE, static_cast<std::size_t>(end_addr - addr));
            total_bytes_searched += bytes_to_read;

            Mem().ReadBlock(addr, buffer.data(), bytes_to_read);

            for (std::size_t offset = 0; offset < bytes_to_read - 1; offset += 1) {
                uint16_t value = ReadLE16(buffer.data(), offset);
                if (value == target_value) {
                    found_addresses.push_back(addr + offset);
                }
            }

            // AÑADIDO: pausa cada 100 bloques para que el juego respire
            blocks_since_yield++;
            if (blocks_since_yield >= 100) {
                blocks_since_yield = 0;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
    }

    LOG_INFO(
        HW_Memory,
        "poke_export: Búsqueda completada. Escaneados {} bytes. Encontradas {} ocurrencias de {}",
        total_bytes_searched, found_addresses.size(), value_name);

    return found_addresses;
}

static void ReadCurrentHPValues() {
    if (g_hp_address_candidates.empty()) {
        return;
    }

    g_search_count++;

    for (VAddr addr : g_hp_address_candidates) {
        uint16_t current_value = 0;
        Mem().ReadBlock(addr, reinterpret_cast<uint8_t*>(&current_value), sizeof(current_value));

        // Guardar todos los valores, no solo los que parecen HP
        g_hp_address_history[addr].push_back(current_value);

        // Limitar el historial a 10 valores por dirección
        if (g_hp_address_history[addr].size() > 10) {
            g_hp_address_history[addr].erase(g_hp_address_history[addr].begin());
        }
    }
}

// Función para mostrar los valores actuales
void DisplayCurrentHPValues() {
    if (g_hp_address_candidates.empty()) {
        WriteToLogFile("No hay direcciones candidatas para mostrar.");
        return;
    }

    std::stringstream all_output; // acumulamos todo

    all_output << "Lectura #" << g_search_count << " - Valores actuales de "
               << g_hp_address_candidates.size() << " direcciones:\n";

    size_t max_to_show = std::min(g_hp_address_candidates.size(), size_t(50000));
    for (size_t i = 0; i < max_to_show; ++i) {
        VAddr addr = g_hp_address_candidates[i];
        auto it = g_hp_address_history.find(addr);

        all_output << "  " << (i + 1) << ": 0x" << std::hex << std::uppercase << addr << " : ";
        if (it != g_hp_address_history.end() && !it->second.empty()) {
            const auto& history = it->second;
            for (size_t j = 0; j < history.size(); ++j) {
                if (j > 0)
                    all_output << ", ";
                all_output << std::dec << history[j];
            }
        } else {
            all_output << "sin datos";
        }
        all_output << "\n";

        if (i < 20) {
            LOG_INFO(HW_Memory, "poke_export: {}", ("  " + std::to_string(i + 1)));
        }
    }

    if (g_hp_address_candidates.size() > max_to_show) {
        all_output << "  ... y " << (g_hp_address_candidates.size() - max_to_show) << " mas\n";
    }

    all_output << "Total de lecturas: " << g_search_count << "\n";

    // Una sola escritura/flush para TODO el bloque
    WriteToLogFile(all_output.str());
}

void LogBattleMemoryBetweenSlots() {
    std::filesystem::path export_dir_p = std::filesystem::current_path() / "user" / "rtp" / "p";
    std::filesystem::create_directories(export_dir_p);
    std::filesystem::path out_txt_path = export_dir_p / "battlePIDSlot.txt";

    std::ofstream ofs(out_txt_path, std::ios::app);
    if (!ofs.is_open())
        return;

    // Verificar que los dos primeros slots tengan dirección válida
    if (BATTLE_HP_SLOT[0] == 0 || BATTLE_HP_SLOT[1] == 0) {
        ofs << "Direcciones de slots 0 o 1 no válidas.\n";
        ofs.close();
        return;
    }

    VAddr start_addr = BATTLE_HP_SLOT[0];
    VAddr end_addr = BATTLE_HP_SLOT[1];
    if (end_addr <= start_addr) {
        ofs << "Error: end_addr <= start_addr\n";
        ofs.close();
        return;
    }

    size_t dump_size = static_cast<size_t>(end_addr - start_addr);
    std::vector<uint8_t> buffer(dump_size);

    Mem().ReadBlock(start_addr, buffer.data(), buffer.size());

    ofs << "=== Volcado de memoria entre slots 0 y 1 ===\n";
    ofs << "Direcciones: 0x" << std::hex << start_addr << " -> 0x" << end_addr << std::dec << "\n";

    for (size_t i = 0; i < buffer.size(); ++i) {
        if (i % 16 == 0)
            ofs << "\n0x" << std::hex << (start_addr + i) << ": " << std::dec;
        ofs << std::hex << static_cast<int>(buffer[i]) << " ";
    }
    ofs << "\n=== Fin del volcado ===\n";

    ofs.close();
}


void LogMemoryToFile(VAddr direccion, int size) {

    char buf[MAX_PATH];
    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::filesystem::path exeDir(buf);
    exeDir = exeDir.parent_path();

    std::filesystem::path export_dir_p = exeDir / "user" / "rtp" / "p";
    std::filesystem::create_directories(export_dir_p);
    std::filesystem::path out_txt_path = export_dir_p / "MemoryDump.txt";

    std::ofstream ofs(out_txt_path, std::ios::app);
    if (!ofs.is_open())
        return;

    // Verificar que los dos primeros slots tengan dirección válida
    if (direccion == 0) {
        ofs << "Direccion no válida.\n";
        ofs.close();
        return;
    }

    VAddr start_addr = direccion;
    VAddr end_addr = direccion + size;

    size_t dump_size = static_cast<size_t>(end_addr - start_addr);
    std::vector<uint8_t> buffer(dump_size);

    Mem().ReadBlock(start_addr, buffer.data(), buffer.size());

    ofs << "=== Volcado de memoria entre " << start_addr << " y " << end_addr << " ===\n ";
    ofs << "Direcciones: 0x" << std::hex << start_addr << " -> 0x" << end_addr << std::dec << "\n";

    for (size_t i = 0; i < buffer.size(); ++i) {
        if (i % 16 == 0)
            ofs << "\n0x" << std::hex << (start_addr + i) << ": " << std::dec;
        ofs << std::hex << static_cast<int>(buffer[i]) << " ";
    }
    ofs << "\n=== Fin del volcado ===\n";

    ofs.close();
}

} // namespace PokeMemory
