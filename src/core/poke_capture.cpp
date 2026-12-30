#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <unordered_set>
#include <vector>
#include <windows.h>
#include "poke_capture.h"

#include "common/logging/log.h"
#include "core/core.h"
#include "core/global.h"
#include "core/memory.h"
#include "poke_export.h"
#include "poke_memory.h"
#include "poke_reader.h"

using namespace Memory;
using namespace PokeExport;

namespace fs = std::filesystem;

namespace PokemonCapture {

std::set<uint16_t> g_visitedRoutes;

std::unordered_set<int> g_caught;

MemorySystem& Mem() {
    return Core::Global<Core::System>().Memory();
}
// Purga slots vacios de un array
void RemoveEmptySlots(ItemEntry arr[], size_t count) {
    size_t writeIndex = 0;
    for (size_t readIndex = 0; readIndex < count; ++readIndex) {
        if (arr[readIndex].id != 0) {
            // Copiar slot válido a la posición correcta
            if (writeIndex != readIndex) {
                arr[writeIndex] = arr[readIndex];
            }
            writeIndex++;
        }
    }

    // Vaciar el resto
    for (size_t i = writeIndex; i < count; ++i) {
        arr[i] = ItemEntry{};
    }
}

// Guarda set de rutas a archivo binario
void saveVisitedRoutes() {
    char buf[MAX_PATH];
    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::filesystem::path exeDir(buf);
    exeDir = exeDir.parent_path();
    fs::path filePath = exeDir / "user" / "rtp" / "p" / "visRou.bin";
    fs::create_directories(filePath.parent_path());

    std::ofstream outFile(filePath, std::ios::binary);
    if (!outFile) {
        LOG_INFO(HW_Memory, "poke_capture: ERROR AL ESCRIBIR EL ARCHIVO");
        return;
    }

    uint64_t size = g_visitedRoutes.size();
    outFile.write(reinterpret_cast<const char*>(&size), sizeof(size));

    for (auto val : g_visitedRoutes) {
        outFile.write(reinterpret_cast<const char*>(&val), sizeof(val));
    }
    outFile.close();
}

// Cargar set de rutas desde archivo binario
void loadVisitedRoutes() {
    char buf[MAX_PATH];
    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::filesystem::path exeDir(buf);
    exeDir = exeDir.parent_path();
    fs::path filePath = exeDir / "user" / "rtp" / "p" / "visRou.bin";

    std::ifstream inFile(filePath, std::ios::binary);
    if (!inFile) {
        LOG_INFO(HW_Memory, "poke_capture: ERROR AL ABRIR EL ARCHIVO");
        return;
    }

    uint64_t size;
    inFile.read(reinterpret_cast<char*>(&size), sizeof(size));

    g_visitedRoutes.clear(); // Limpiar antes de cargar
    for (uint64_t i = 0; i < size; ++i) {
        uint16_t val;
        inFile.read(reinterpret_cast<char*>(&val), sizeof(val));
        g_visitedRoutes.insert(val);
    }
    std::string stringValores = "";
    int c = 0;
    for (const auto& val : g_visitedRoutes) {
        stringValores += std::to_string(val) + ", ";
        c++;
        if (c % 10 == 0 && c!= 0) {
            stringValores += "\n";
        }
    }

    LOG_INFO(HW_Memory, "poke_capture: CARGANDO VALORES DESDE EL ARCHIVO: {}", stringValores);
    inFile.close();
}

void loadCaughtPokemon() {
    g_caught.clear();
    int species;
    const int pcSize = PokeExport::GetCurrentTitle() == "ORAS" ? PC_SIZE_ORAS : PC_SIZE_USUM;
    for (int i = 0; i < pcSize; i++) {
        species = PokeExport::ReadPkPCSlot(i);
        if (species != 0) {
            g_caught.insert(species);
        }
    }
    for (int i = 0; i < PARTY_SIZE; i++) {
        species = g_partyData[i].species;
        if (species != 0) {
            g_caught.insert(species);
        }
    }
}

bool hasEvolutionLine(int species) {
    int evolutionLine = evolutionLines[species];
    for (int c : g_caught) {
        if (evolutionLines[c] == evolutionLine) {
            return true;
        }
    }
    return false;
}

[[maybe_unused]]
bool ExportMainPocketToTxt() {
    namespace fs = std::filesystem;
    LOG_INFO(HW_Memory, "poke_capture: ExportMainPocketToTxt()");

    // Obtener el directorio del ejecutable (igual que el resto de funciones del archivo)
    char buf[MAX_PATH];
    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::filesystem::path exeDir(buf);
    exeDir = exeDir.parent_path();

    // Construir ruta de exportación
    fs::path export_dir = exeDir / "user" / "rtp" / "p";

    // Crear directorios si no existen
    std::error_code ec;
    fs::create_directories(export_dir, ec);
    if (ec) {
        LOG_INFO(HW_Memory, "poke_capture: ERROR AL CREAR DIRECTORIO PARA EXPORT: {}",
                 ec.message());
        return false; // fallo al crear directorio
    }

    fs::path file_path = export_dir / "MainPocket.txt";
    std::ofstream ofs(file_path);
    if (!ofs.is_open()) {
        LOG_INFO(HW_Memory, "poke_capture: ERROR AL ABRIR EL ARCHIVO MainPocket.txt EN: {}",
                 file_path.string());
        return false;
    }

    // Encabezado opcional
    ofs << "Slot\tItemID\tQuantity\n";

    // Escribir cada slot
    std::string title = PokeExport::GetCurrentTitle();
    if (title == "ORAS") {
        for (size_t i = 0; i < SLOT_COUNT_ORAS; ++i) {
            ofs << i << '\t' << g_MainPocket_ORAS[i].id << '\t' << g_MainPocket_ORAS[i].qty << '\n';
        }
    } else if (title == "USUM") {
        for (size_t i = 0; i < SLOT_COUNT_USUM; ++i) {
            ofs << i << '\t' << g_MainPocket_USUM[i].id << '\t' << g_MainPocket_USUM[i].qty << '\n';
        }
    } else {
        LOG_INFO(HW_Memory, "poke_capture: TITULO DESCONOCIDO EN EXPORT: {}", title);
    }

    ofs.close();
    LOG_INFO(HW_Memory, "poke_capture: MainPocket.txt EXPORTADO EN: {}", file_path.string());
    return true;
}

void GiveItemUSUM(uint16_t amount = 10, uint16_t itemId = 3) {
    std::vector<uint8_t> buffer(SLOT_COUNT_USUM * SLOT_SIZE);
    Mem().ReadBlock(POCKET_START_USUM, buffer.data(), buffer.size());

    int existingSlot = -1;
    int emptySlot = -1;

    for (size_t i = 0; i < SLOT_COUNT_USUM; ++i) {
        size_t off = i * 4;
        uint32_t value = buffer[off] | (buffer[off + 1] << 8) | (buffer[off + 2] << 16) |
                         (buffer[off + 3] << 24);
        uint16_t id = value & 0x3FF;

        if (id == itemId && existingSlot == -1) {
            existingSlot = static_cast<int>(i);
        }
        if (id == 0 && emptySlot == -1) {
            emptySlot = static_cast<int>(i);
        }
    }

    int targetSlot = (existingSlot != -1) ? existingSlot : emptySlot;
    if (targetSlot == -1) {
        LOG_INFO(HW_Memory, "poke_capture: NO HAY SITIO PARA DAR SUPERBALLS EN USUM");
        return;
    }

    size_t off = targetSlot * 4;
    uint32_t value =
        buffer[off] | (buffer[off + 1] << 8) | (buffer[off + 2] << 16) | (buffer[off + 3] << 24);
    uint16_t id = value & 0x3FF;
    uint16_t qty = (value >> 10) & 0x3FF;
    uint16_t freeSpaceIndex = (value >> 20) & 0x3FF;
    uint8_t isNew = (value & 0x40000000) ? 1 : 0;

    id = itemId;
    qty = static_cast<uint16_t>(std::min<uint32_t>(qty + amount, 0x3FF)); // clamp por si acaso

    uint32_t newValue = (id & 0x3FF) | ((qty & 0x3FF) << 10) |
                        ((static_cast<uint32_t>(freeSpaceIndex) & 0x3FF) << 20) |
                        (isNew ? 0x40000000u : 0u);

    buffer[off + 0] = newValue & 0xFF;
    buffer[off + 1] = (newValue >> 8) & 0xFF;
    buffer[off + 2] = (newValue >> 16) & 0xFF;
    buffer[off + 3] = (newValue >> 24) & 0xFF;

    LOG_INFO(HW_Memory, "poke_capture: DANDO {} SUPERBALLS (ID {}) EN SLOT {}", amount, itemId,
             targetSlot);
    Mem().WriteBlock(POCKET_START_USUM, buffer.data(), buffer.size());
}

bool ShouldRemove() {

    //Otra vez, por si acaso (yo que se)
    PokeExport::ExportWild();

    LOG_INFO(HW_Memory, "poke_capture: ShouldRemove() contra pokemon: {}, {}, {}, {}, {}",
             g_wildData[0].species, g_wildData[1].species, g_wildData[2].species,
             g_wildData[3].species, g_wildData[4].species);

    char buf[MAX_PATH];
    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::filesystem::path exeDir(buf);
    exeDir = exeDir.parent_path();

    const bool isORAS = PokeExport::GetCurrentTitle() == "ORAS";

    if (isORAS && fs::exists(exeDir / "user" / "rtp" / "p" / "DEp_Map.bin")) {
        return false;
    }

    // Contra entrenadores NO
    if (PokeExport::isBattleTrainer()) {
        LOG_INFO(HW_Memory, "poke_capture: COMBATE CONTRA ENTRENADOR");
        return false;
    }

    loadVisitedRoutes();
    uint16_t currentMapID = PokeExport::ExportMapID();
    LOG_INFO(HW_Memory, "poke_capture: MAPA ACTUAL: {}", currentMapID);

    // Si hay Shiny NO (Pero se marca la ruta)
    for (int i = 0; i < MAX_WILDS; i++) {
        if (g_wildData[i].isShiny) {
            LOG_INFO(HW_Memory, "poke_capture: POKEMON SALVAJE SHINY");
            if (PokeExport::isBattle()) {
                LOG_INFO(HW_Memory, "poke_capture: MARCANDO RUTA ACTUAL COMO VISITADA: {}",
                         currentMapID);
                g_visitedRoutes.insert(currentMapID);
                saveVisitedRoutes();
            }
            return false;
        }
    }

    //Nubes de polvo o variaciones raras SI
    if (!isORAS && currentMapID == 0) {
        LOG_INFO(HW_Memory, "poke_capture: MAPA ACTUAL = 0, BATALLA CONTRA ENTRENADOR/TOTEM");
        return true;
    }
    if (!isORAS && currentMapID > 300) {
        LOG_INFO(HW_Memory, "poke_capture: MAPA ACTUAL > 300, MAPA INVALIDO, NO SE MARCA RUTA");
        return true;
    }

    // Si tienes rol tematico o monotype SI (Antes de marcar ruta como explorada)
    std::string rol = PokeReader::getRol();
    if (rol.starts_with("tematico") || rol.starts_with("monotype")) {
        LOG_INFO(HW_Memory, "poke_capture: ROL MONOTYPE O TEMATICO");
        return true;
    }

    // Si tienes rol eviolite y es poke max evo SI (Antes de marcar ruta como explorada)
    if (rol == "eviolite") {
        for (int i = 0; i < MAX_WILDS; i++) {
            // Comprueba si la especie esta en el set de especies de legendarios
            if (evioliteExcludedSpecies.find(g_wildData[i].species) !=
                evioliteExcludedSpecies.end()) {
                LOG_INFO(HW_Memory, "poke_capture: POKEMON EVOLUCIONADO EN ROL EVIOLITE");
                return true;
            }
        }
    }

    // Si hay legendarios SI (Antes de marcar ruta como explorada)
    const auto& legendarySpecies = isORAS ? legendarySpecies_ORAS : legendarySpecies_USUM;
    for (int i = 0; i < MAX_WILDS; i++) {
        // Comprueba si la especie esta en el set de especies de legendarios
        if (legendarySpecies.find(g_wildData[i].species) != legendarySpecies.end()) {
            LOG_INFO(HW_Memory, "poke_capture: POKEMON LEGENDARIO");
            return true;
        }
    }



    // Si el jugador ya tiene a un pokemon de esa familia evolutiva SI (no se marca la ruta)
    for (int i = 0; i < MAX_WILDS; i++) {
        // Comprueba si la especie esta en la evolution line de otro ya capturado
        if (hasEvolutionLine(g_wildData[i].species) && g_wildData[i].species != 0) {
            LOG_INFO(HW_Memory, "poke_capture: POKEMON YA CAPTURADO (LINEA EVOLUTIVA)");
            return true;
        }
    }

    // Ruta ya visitada SI
    if (g_visitedRoutes.find(currentMapID) != g_visitedRoutes.end()) {
        LOG_INFO(HW_Memory, "poke_capture: RUTA YA VISITADA");
        return true;
    }

    // Si llega aqui significa que es contra pokemon salvaje, ruta nueva y no hay shiny ni
    // legendario.
    std::filesystem::path firstPokeballFlag = exeDir / "user" / "rtp" / "p" / "haspkb.bin";
    if (fs::exists(firstPokeballFlag)) { // Solo marcar las rutas cuando el jugador haya obtenido
                                         // las primeras PokeBall

        if (PokeExport::isBattle()) {
            LOG_INFO(HW_Memory, "poke_capture: MARCANDO RUTA ACTUAL COMO VISITADA: {}",
                     currentMapID);
            g_visitedRoutes.insert(currentMapID);
            saveVisitedRoutes();
        }
    }
    saveVisitedRoutes();
    LOG_INFO(HW_Memory, "poke_capture: NADA RELEVANTE PARA LA CAPTURA");
    return false;
}

// Quita las PokeBall
bool RemovePokeballs() {
    LOG_INFO(HW_Memory, "poke_capture: RemovePokeBalls()");
    // Cargar todos los pokemon capturados
    loadCaughtPokemon();

    // Eliminar objetos prohibidos SIEMPRE, sin condición
    RemoveBannedItems();

    char buf[MAX_PATH];
    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::filesystem::path exeDir(buf);
    exeDir = exeDir.parent_path();
    std::filesystem::path firstPokeballFlag = exeDir / "user" / "rtp" / "p" / "haspkb.bin";

    // si no existe la flag, comprobar si hay que crearla
    if (!fs::exists(firstPokeballFlag)) {
        if (PokeExport::GetCurrentTitle() == "ORAS") {
            std::vector<uint8_t> buffer(SLOT_COUNT_ORAS * SLOT_SIZE);
            Mem().ReadBlock(POCKET_START_ORAS, buffer.data(), buffer.size());
            for (size_t i = 0; i < SLOT_COUNT_ORAS; ++i) {
                size_t off = i * 4;
                uint16_t id = buffer[off] | (buffer[off + 1] << 8);
                uint16_t qty = buffer[off + 2] | (buffer[off + 3] << 8);
                if (PokeballContains(id)) { // Pokéball
                    if (qty != 0) {
                        std::ofstream file(firstPokeballFlag, std::ios::binary);

                        break;
                    }
                }
            }
        } else if (PokeExport::GetCurrentTitle() == "USUM") {
            std::vector<uint8_t> buffer(SLOT_COUNT_USUM * SLOT_SIZE);
            Mem().ReadBlock(POCKET_START_USUM, buffer.data(), buffer.size());
            for (size_t i = 0; i < SLOT_COUNT_USUM; i++) {

                size_t off = i * 4; // stride = 4 bytes por entrada
                uint32_t value = buffer[off] | (buffer[off + 1] << 8) | (buffer[off + 2] << 16) |
                                 (buffer[off + 3] << 24);
                uint16_t id = value & 0x3FF;          // 10 bits
                uint16_t qty = (value >> 10) & 0x3FF; // 10 bits

                if (PokeballContains(id)) { // Pokéball
                    if (qty != 0) {
                        std::ofstream file(firstPokeballFlag, std::ios::binary);
                        GiveItemUSUM(10, 3);
                        break;
                    }
                }
            }
        }
    }

    if (!ShouldRemove()) {
        LOG_INFO(HW_Memory, "poke_capture: NO SE VAN A QUITAR LAS POKEBALL");
        return false;
    }
    LOG_INFO(HW_Memory, "poke_capture: SI SE VAN A QUITAR LAS POKEBALL");

    if (PokeExport::GetCurrentTitle() == "ORAS") {
        std::vector<uint8_t> buffer(SLOT_COUNT_ORAS * SLOT_SIZE);
        Mem().ReadBlock(POCKET_START_ORAS, buffer.data(), buffer.size());

        // Parsear cada slot en id y cantidad y guardarlo en arrays
        for (size_t i = 0; i < SLOT_COUNT_ORAS; ++i) {
            size_t off = i * 4;
            uint16_t id = buffer[off] | (buffer[off + 1] << 8);
            uint16_t qty = buffer[off + 2] | (buffer[off + 3] << 8);
            // LOG_INFO(HW_Memory, "poke_capture: ITEM->  ID: {} QTY: {}", id, qty);

            if (PokeballContains(id)) { // Pokéball
                g_RemovedPokeBalls[PokeballIndexOf(id)].id = id;
                g_RemovedPokeBalls[PokeballIndexOf(id)].qty = qty;
                g_MainPocket_ORAS[i].id = 0;
                g_MainPocket_ORAS[i].qty = 0;
            } else {
                g_MainPocket_ORAS[i].id = id;
                g_MainPocket_ORAS[i].qty = qty;
            }
        }
        RemoveEmptySlots(g_MainPocket_ORAS, SLOT_COUNT_ORAS);
        // Devolver a memoria con los cambios hechos
        for (size_t i = 0; i < SLOT_COUNT_ORAS; ++i) {
            size_t off = i * SLOT_SIZE;
            buffer[off + 0] = g_MainPocket_ORAS[i].id & 0xFF;
            buffer[off + 1] = g_MainPocket_ORAS[i].id >> 8;
            buffer[off + 2] = g_MainPocket_ORAS[i].qty & 0xFF;
            buffer[off + 3] = g_MainPocket_ORAS[i].qty >> 8;
        }
        // Escribir el bloque completo en memoria
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria removePokeball");
        Mem().WriteBlock(POCKET_START_ORAS, buffer.data(), buffer.size());
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        std::vector<uint8_t> buffer(SLOT_COUNT_USUM * SLOT_SIZE);
        Mem().ReadBlock(POCKET_START_USUM, buffer.data(), buffer.size());

        int pokeballCount = 0;
        // Parsear cada slot en id y cantidad y guardarlo en arrays
        for (size_t i = 0; i < SLOT_COUNT_USUM; ++i) {
            size_t off = i * 4; // stride = 4 bytes por entrada
            uint32_t value = buffer[off] | (buffer[off + 1] << 8) | (buffer[off + 2] << 16) |
                             (buffer[off + 3] << 24);
            uint16_t id = value & 0x3FF;
            uint16_t qty = (value >> 10) & 0x3FF;
            uint16_t freeSpaceIndex = (value >> 20) & 0x3FF;
            uint8_t isNew = (value & 0x40000000) ? 1 : 0;

            if (PokeballContains(id)) { // Pokéball
                pokeballCount++;
                g_RemovedPokeBalls[PokeballIndexOf(id)].id = id;
                g_RemovedPokeBalls[PokeballIndexOf(id)].qty = qty;
                g_MainPocket_USUM[i].id = 0;
                g_MainPocket_USUM[i].qty = 0;
                g_MainPocket_USUM[i].flag_byte2 = 0;
                g_MainPocket_USUM[i].flag_byte3 = 0;
            } else {
                g_MainPocket_USUM[i].id = id;
                g_MainPocket_USUM[i].qty = qty;
                g_MainPocket_USUM[i].flag_byte2 = isNew;          // ahora guarda el flag "Nuevo"
                g_MainPocket_USUM[i].flag_byte3 = freeSpaceIndex; // ahora guarda el FreeSpaceIndex
            }
        }
        LOG_INFO(HW_Memory, "poke_export: Se han eliminado {} Pokéballs", pokeballCount);
        RemoveEmptySlots(g_MainPocket_USUM, SLOT_COUNT_USUM);
        // Devolver a memoria con los cambios hechos
        for (size_t i = 0; i < SLOT_COUNT_USUM; ++i) {
            size_t off = i * SLOT_SIZE; // SLOT_SIZE = 4
            uint16_t id = g_MainPocket_USUM[i].id;
            uint16_t qty = g_MainPocket_USUM[i].qty;
            uint16_t freeSpaceIndex = g_MainPocket_USUM[i].flag_byte3;
            uint8_t isNew = g_MainPocket_USUM[i].flag_byte2;

            uint32_t value = (id & 0x3FF) | ((qty & 0x3FF) << 10) |
                             ((static_cast<uint32_t>(freeSpaceIndex) & 0x3FF) << 20) |
                             (isNew ? 0x40000000u : 0u);

            buffer[off + 0] = value & 0xFF;
            buffer[off + 1] = (value >> 8) & 0xFF;
            buffer[off + 2] = (value >> 16) & 0xFF;
            buffer[off + 3] = (value >> 24) & 0xFF;
        }
        // Escribir el bloque completo en memoria
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria removePokeball");

        Mem().WriteBlock(POCKET_START_USUM, buffer.data(), buffer.size());
    }

    ExportMainPocketToTxt();
    return true;
}

void RemoveCandies() {
    LOG_INFO(HW_Memory, "poke_capture: RemoveCandies()");

    if (PokeExport::GetCurrentTitle() == "ORAS") { // ORAS
        std::vector<uint8_t> buffer(MEDICINE_SLOT_COUNT_ORAS * SLOT_SIZE);
        Mem().ReadBlock(MEDICINE_POCKET_START_ORAS, buffer.data(), buffer.size());
        ItemEntry bolsillo_medicina[MEDICINE_SLOT_COUNT_ORAS];
        // Parsear cada slot en id y cantidad y guardarlo en arrays
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_ORAS; ++i) {
            size_t off = i * SLOT_SIZE;
            uint16_t id = buffer[off] | (buffer[off + 1] << 8);
            uint16_t qty = buffer[off + 2] | (buffer[off + 3] << 8);
            LOG_INFO(HW_Memory, "poke_capture: id: {}, qty: {}", id, qty);

            if (id == 50) {
                bolsillo_medicina[i].id = 0;
                bolsillo_medicina[i].qty = 0;
            } else {
                bolsillo_medicina[i].id = id;
                bolsillo_medicina[i].qty = qty;
            }
        }
        RemoveEmptySlots(bolsillo_medicina, MEDICINE_SLOT_COUNT_ORAS);
        // Devolver a memoria con los cambios hechos
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_ORAS; ++i) {

            size_t off = i * SLOT_SIZE;
            buffer[off + 0] = bolsillo_medicina[i].id & 0xFF;
            buffer[off + 1] = bolsillo_medicina[i].id >> 8;
            buffer[off + 2] = bolsillo_medicina[i].qty & 0xFF;
            buffer[off + 3] = bolsillo_medicina[i].qty >> 8;
        }
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria removeCandies");
        Mem().WriteBlock(MEDICINE_POCKET_START_ORAS, buffer.data(), buffer.size());

    } else if (PokeExport::GetCurrentTitle() == "USUM") { // USUM

        std::vector<uint8_t> buffer(MEDICINE_SLOT_COUNT_USUM * SLOT_SIZE);
        Mem().ReadBlock(MEDICINE_POCKET_START_USUM, buffer.data(), buffer.size());
        ItemEntry bolsillo_medicina[MEDICINE_SLOT_COUNT_USUM];
        // Parsear cada slot en id y cantidad y guardarlo en arrays
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_USUM; ++i) {
            size_t off = i * 4; // stride = 4 bytes por entrada
            uint32_t value = buffer[off] | (buffer[off + 1] << 8) | (buffer[off + 2] << 16) |
                             (buffer[off + 3] << 24);
            uint16_t id = value & 0x3FF;
            uint16_t qty = (value >> 10) & 0x3FF;
            uint16_t freeSpaceIndex = (value >> 20) & 0x3FF;
            uint8_t isNew = (value & 0x40000000) ? 1 : 0;
            LOG_INFO(HW_Memory, "poke_capture: id: {}, qty: {}", id, qty);

            if (id == 50) {
                bolsillo_medicina[i].id = 0;
                bolsillo_medicina[i].qty = 0;
                bolsillo_medicina[i].flag_byte2 = 0;
                bolsillo_medicina[i].flag_byte3 = 0;
            } else {
                bolsillo_medicina[i].id = id;
                bolsillo_medicina[i].qty = qty;
                bolsillo_medicina[i].flag_byte2 = isNew;
                bolsillo_medicina[i].flag_byte3 = freeSpaceIndex;
            }
        }
        RemoveEmptySlots(bolsillo_medicina, MEDICINE_SLOT_COUNT_USUM);
        // Devolver a memoria con los cambios hechos
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_USUM; ++i) {
            size_t off = i * SLOT_SIZE; // SLOT_SIZE = 4
            uint16_t id = bolsillo_medicina[i].id;
            uint16_t qty = bolsillo_medicina[i].qty;
            uint16_t freeSpaceIndex = bolsillo_medicina[i].flag_byte3;
            uint8_t isNew = bolsillo_medicina[i].flag_byte2;

            uint32_t value = (id & 0x3FF) | ((qty & 0x3FF) << 10) |
                             ((static_cast<uint32_t>(freeSpaceIndex) & 0x3FF) << 20) |
                             (isNew ? 0x40000000u : 0u);

            buffer[off + 0] = value & 0xFF;
            buffer[off + 1] = (value >> 8) & 0xFF;
            buffer[off + 2] = (value >> 16) & 0xFF;
            buffer[off + 3] = (value >> 24) & 0xFF;
        }
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria removeCandies");
        Mem().WriteBlock(MEDICINE_POCKET_START_USUM, buffer.data(), buffer.size());
    }
}

// Devuelve las PokeBalls
bool RestorePokeballs() {
    // Devolver las Pokeball
    LOG_INFO(HW_Memory, "poke_capture: RestorePokeBalls()");

    size_t insertCount = 0;
    for (size_t i = 0; i < POKEBALL_SLOT_COUNT; ++i) {
        if (g_RemovedPokeBalls[i].qty != 0) {
            insertCount++;
            LOG_INFO(HW_Memory, "poke_capture: Encontrada una pokeball a devolver");
        }
    }
    if (insertCount == 0) {
        std::memset(g_MainPocket_ORAS, 0, sizeof(g_MainPocket_ORAS));
        std::memset(g_MainPocket_USUM, 0, sizeof(g_MainPocket_USUM));
        std::memset(g_RemovedPokeBalls, 0, sizeof(g_RemovedPokeBalls));
        return true;
    }

    if (PokeExport::GetCurrentTitle() == "ORAS") { // ORAS

        std::vector<uint8_t> buffer(SLOT_COUNT_ORAS * SLOT_SIZE);
        Mem().ReadBlock(POCKET_START_ORAS, buffer.data(), buffer.size());
        // Parsear cada slot en id y cantidad y guardarlo en arrays (por si se han gastado items)
        for (size_t i = 0; i < SLOT_COUNT_ORAS; ++i) {
            size_t off = i * 4;
            uint16_t id = buffer[off] | (buffer[off + 1] << 8);
            uint16_t qty = buffer[off + 2] | (buffer[off + 3] << 8);
            g_MainPocket_ORAS[i].id = id;
            g_MainPocket_ORAS[i].qty = qty;
        }

        // Desplazar MainPocket hacia abajo para dejar espacio
        // memmove permite solapamiento sin problemas
        memmove(&g_MainPocket_ORAS[insertCount], // destino
                &g_MainPocket_ORAS[0],           // origen
                (SLOT_COUNT_ORAS - insertCount) * sizeof(ItemEntry));

        // Insertar los removed balls al inicio
        size_t writeIndex = 0;
        for (size_t i = 0; i < POKEBALL_SLOT_COUNT; ++i) {
            if (g_RemovedPokeBalls[i].qty != 0) {
                g_MainPocket_ORAS[writeIndex++] = g_RemovedPokeBalls[i];
            }
        }

        // Devolver a memoria con los cambios hechos
        for (size_t i = 0; i < SLOT_COUNT_ORAS; ++i) {
            size_t off = i * SLOT_SIZE;
            buffer[off + 0] = g_MainPocket_ORAS[i].id & 0xFF;
            buffer[off + 1] = g_MainPocket_ORAS[i].id >> 8;
            buffer[off + 2] = g_MainPocket_ORAS[i].qty & 0xFF;
            buffer[off + 3] = g_MainPocket_ORAS[i].qty >> 8;
        }
        // Escribir el bloque completo en memoria
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria restorePokeball");
        Mem().WriteBlock(POCKET_START_ORAS, buffer.data(), buffer.size());
        // Vaciar los arrays globales
        std::memset(g_MainPocket_ORAS, 0, sizeof(g_MainPocket_ORAS));
        std::memset(g_RemovedPokeBalls, 0, sizeof(g_RemovedPokeBalls));

    } else if (PokeExport::GetCurrentTitle() == "USUM") { // USUM

        std::vector<uint8_t> buffer(SLOT_COUNT_USUM * SLOT_SIZE);
        Mem().ReadBlock(POCKET_START_USUM, buffer.data(), buffer.size());
        // Parsear cada slot en id y cantidad y guardarlo en arrays (por si se han gastado items)
        for (size_t i = 0; i < SLOT_COUNT_USUM; ++i) {
            size_t off = i * 4; // stride = 4 bytes por entrada
            uint32_t value = buffer[off] | (buffer[off + 1] << 8) | (buffer[off + 2] << 16) |
                             (buffer[off + 3] << 24);
            uint16_t id = value & 0x3FF;
            uint16_t qty = (value >> 10) & 0x3FF;
            uint16_t freeSpaceIndex = (value >> 20) & 0x3FF;
            uint8_t isNew = (value & 0x40000000) ? 1 : 0;

            g_MainPocket_USUM[i].id = id;
            g_MainPocket_USUM[i].qty = qty;
            g_MainPocket_USUM[i].flag_byte2 = isNew;
            g_MainPocket_USUM[i].flag_byte3 = freeSpaceIndex;
        }
        // Desplazar MainPocket hacia abajo para dejar espacio
        // memmove permite solapamiento sin problemas
        memmove(&g_MainPocket_USUM[insertCount], // destino
                &g_MainPocket_USUM[0],           // origen
                (SLOT_COUNT_USUM - insertCount) * sizeof(ItemEntry));

        // Insertar los removed balls al inicio
        size_t writeIndex = 0;
        for (size_t i = 0; i < POKEBALL_SLOT_COUNT; ++i) {
            if (g_RemovedPokeBalls[i].qty != 0) {
                g_MainPocket_USUM[writeIndex++] = g_RemovedPokeBalls[i];
            }
        }

        // Devolver a memoria con los cambios hechos
        for (size_t i = 0; i < SLOT_COUNT_USUM; ++i) {
            size_t off = i * SLOT_SIZE; // SLOT_SIZE = 4
            uint16_t id = g_MainPocket_USUM[i].id;
            uint16_t qty = g_MainPocket_USUM[i].qty;
            uint16_t freeSpaceIndex = g_MainPocket_USUM[i].flag_byte3;
            uint8_t isNew = g_MainPocket_USUM[i].flag_byte2;

            uint32_t value = (id & 0x3FF) | ((qty & 0x3FF) << 10) |
                             ((static_cast<uint32_t>(freeSpaceIndex) & 0x3FF) << 20) |
                             (isNew ? 0x40000000u : 0u);

            buffer[off + 0] = value & 0xFF;
            buffer[off + 1] = (value >> 8) & 0xFF;
            buffer[off + 2] = (value >> 16) & 0xFF;
            buffer[off + 3] = (value >> 24) & 0xFF;
        }
        // Escribir el bloque completo en memoria
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria restorePokeball");
        Mem().WriteBlock(POCKET_START_USUM, buffer.data(), buffer.size());
        // Vaciar los arrays globales
        std::memset(g_MainPocket_USUM, 0, sizeof(g_MainPocket_USUM));
        std::memset(g_RemovedPokeBalls, 0, sizeof(g_RemovedPokeBalls));
    }

    return true;
}

void RemoveBannedItems() {
    LOG_INFO(HW_Memory, "poke_capture: RemoveBannedItems()");
    if (PokeExport::GetCurrentTitle() == "ORAS") {
        std::vector<uint8_t> buffer(MEDICINE_SLOT_COUNT_ORAS * SLOT_SIZE);
        Mem().ReadBlock(MEDICINE_POCKET_START_ORAS, buffer.data(), buffer.size());
        ItemEntry pocket[MEDICINE_SLOT_COUNT_ORAS];
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_ORAS; ++i) {
            size_t off = i * SLOT_SIZE;
            uint16_t id = buffer[off] | (buffer[off + 1] << 8);
            uint16_t qty = buffer[off + 2] | (buffer[off + 3] << 8);
            if (kBannedItemIds.find(id) != kBannedItemIds.end()) {
                LOG_INFO(HW_Memory, "poke_capture: ELIMINANDO OBJETO PROHIBIDO ID {} (ORAS)", id);
                pocket[i].id = 0;
                pocket[i].qty = 0;
            } else {
                pocket[i].id = id;
                pocket[i].qty = qty;
            }
        }
        RemoveEmptySlots(pocket, MEDICINE_SLOT_COUNT_ORAS);
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_ORAS; ++i) {
            size_t off = i * SLOT_SIZE;
            buffer[off + 0] = pocket[i].id & 0xFF;
            buffer[off + 1] = pocket[i].id >> 8;
            buffer[off + 2] = pocket[i].qty & 0xFF;
            buffer[off + 3] = pocket[i].qty >> 8;
        }
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria removeBannedItems (ORAS)");
        Mem().WriteBlock(MEDICINE_POCKET_START_ORAS, buffer.data(), buffer.size());
    } else if (PokeExport::GetCurrentTitle() == "USUM") {
        std::vector<uint8_t> buffer(MEDICINE_SLOT_COUNT_USUM * SLOT_SIZE);
        Mem().ReadBlock(MEDICINE_POCKET_START_USUM, buffer.data(), buffer.size());
        ItemEntry pocket[MEDICINE_SLOT_COUNT_USUM];
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_USUM; ++i) {
            size_t off = i * 4;
            uint32_t value = buffer[off] | (buffer[off + 1] << 8) | (buffer[off + 2] << 16) |
                             (buffer[off + 3] << 24);
            uint16_t id = value & 0x3FF;
            uint16_t qty = (value >> 10) & 0x3FF;
            uint16_t freeSpaceIndex = (value >> 20) & 0x3FF;
            uint8_t isNew = (value & 0x40000000) ? 1 : 0;
            if (kBannedItemIds.find(id) != kBannedItemIds.end()) {
                LOG_INFO(HW_Memory, "poke_capture: ELIMINANDO OBJETO PROHIBIDO ID {} (USUM)", id);
                pocket[i].id = 0;
                pocket[i].qty = 0;
                pocket[i].flag_byte2 = 0;
                pocket[i].flag_byte3 = 0;
            } else {
                pocket[i].id = id;
                pocket[i].qty = qty;
                pocket[i].flag_byte2 = isNew;
                pocket[i].flag_byte3 = freeSpaceIndex;
            }
        }
        RemoveEmptySlots(pocket, MEDICINE_SLOT_COUNT_USUM);
        for (size_t i = 0; i < MEDICINE_SLOT_COUNT_USUM; ++i) {
            size_t off = i * SLOT_SIZE;
            uint16_t id = pocket[i].id;
            uint16_t qty = pocket[i].qty;
            uint16_t freeSpaceIndex = pocket[i].flag_byte3;
            uint8_t isNew = pocket[i].flag_byte2;
            uint32_t value = (id & 0x3FF) | ((qty & 0x3FF) << 10) |
                             ((static_cast<uint32_t>(freeSpaceIndex) & 0x3FF) << 20) |
                             (isNew ? 0x40000000u : 0u);
            buffer[off + 0] = value & 0xFF;
            buffer[off + 1] = (value >> 8) & 0xFF;
            buffer[off + 2] = (value >> 16) & 0xFF;
            buffer[off + 3] = (value >> 24) & 0xFF;
        }
        LOG_INFO(HW_Memory, "poke_export: Escribiendo en memoria removeBannedItems (USUM)");
        Mem().WriteBlock(MEDICINE_POCKET_START_USUM, buffer.data(), buffer.size());
    }
}

} // namespace PokemonCapture
