cmake_minimum_required(VERSION 3.21)

# =============================================================================
#  morfIoT - service morfSystem (API HTTP, modules, annonce LAN).
#
#  Le metier vit dans le Hub et les integrations (src/tuya, src/hue, src/tado).
#  Tenir la liste de sources ci-dessous a jour.
# =============================================================================

# Version pilotee par le fichier VERSION (convention morfSystem).
set(MORFIOT_VERSION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MORFIOT_VERSION_FILE}")
file(STRINGS "${MORFIOT_VERSION_FILE}" MORFIOT_VERSION_FROM_FILE LIMIT_COUNT 1)
string(STRIP "${MORFIOT_VERSION_FROM_FILE}" MORFIOT_VERSION_FROM_FILE)

project(morfIoT VERSION "${MORFIOT_VERSION_FROM_FILE}" LANGUAGES CXX)

# --- Standard C++ ---------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- Qt : generation automatique du moc (classes QObject) -----------------
set(CMAKE_AUTOMOC ON)

# Core + Network : serveur HTTP entrant, client HTTP sortant, JSON. Ajouter
# ici les modules Qt dont le METIER a besoin (SerialPort, Sql, ...).
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network)
set(CMAKE_AUTORCC ON)   # page d'administration embarquee (web/web.qrc)

# --- Enregistrement des compilations (best-effort) ------------------------
# Chronometre le vrai travail des compilateurs et signale la duree a
# morfAnalytics (POST /api/monitor/activity), QUEL QUE SOIT le declencheur :
# `cmake --build` direct, `morf upgrade` ou un deploiement morfDeploy (un
# marqueur evite le double comptage cote morfDeploy). Sans URL configuree
# (machine hors parc), c'est un no-op silencieux. A appeler AVANT les cibles.
include("${CMAKE_CURRENT_SOURCE_DIR}/third_party/morf/morfdeploy/record_compile.cmake")
morf_enable_compile_recording()

# --- Dependance morfBeacon (annonce de presence sur le LAN) ---------------
# morfBeacon est EMBARQUE (copie vendoree) dans third_party/morf/beacon, lie
# statiquement : le projet se compile sans dependre d'aucun depot externe, a
# l'identique sous Windows, Linux x64 et Raspberry Pi (ARM64).
# Ne pas editer third_party/ ; resynchroniser avec scripts/sync-morf.(sh|ps1).
if(NOT TARGET morfBeacon::morfBeacon)
    add_subdirectory(third_party/morf/beacon)
endif()

# --- Bibliotheque ---------------------------------------------------------
add_library(morfIoT STATIC
    src/Hub.cpp
    src/Alerts.cpp                        # alertes vers morfNotify
    src/Alerts.h
    src/HttpServer.cpp
    src/Service.cpp
    src/Paths.cpp                         # resolution des emplacements (doctrine FILESYSTEM.md)
    src/tuya/TuyaIntegration.cpp
    src/tuya/TuyaClient.cpp
    src/tuya/TuyaListener.cpp
    src/crypto/AesCbc.cpp
    src/hue/HueIntegration.cpp
    src/tado/TadoIntegration.cpp
    src/xsense/XSenseCrypto.cpp
    src/xsense/XSenseIntegration.cpp
    src/xsense/XSenseLocal.cpp
    src/xsense/XSenseCamera.cpp
    src/xsense/MqttBroker.cpp
    include/morfiot/Device.h
    include/morfiot/Hub.h
    include/morfiot/HttpServer.h
    include/morfiot/Integration.h
    include/morfiot/Service.h
    src/tuya/TuyaIntegration.h
    src/tuya/TuyaListener.h
    src/hue/HueIntegration.h
    src/tado/TadoIntegration.h
    src/xsense/XSenseIntegration.h
    src/xsense/XSenseLocal.h
    src/xsense/MqttBroker.h
)
add_library(morfIoT::morfIoT ALIAS morfIoT)

target_include_directories(morfIoT PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_include_directories(morfIoT PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>)

target_link_libraries(morfIoT
    PUBLIC  Qt6::Core Qt6::Gui Qt6::Network morfBeacon::morfBeacon)

# La bibliotheque est statique : sans ceci la ressource de la page serait ecartee.

# Numero de version accessible depuis le code.
target_compile_definitions(morfIoT PUBLIC MORFIOT_VERSION="${PROJECT_VERSION}")

if(MSVC)
    target_compile_options(morfIoT PRIVATE /utf-8)
endif()

# --- Cible service (le demon autonome) ------------------------------------
add_subdirectory(service)

# Signale la duree de compile a morfAnalytics apres le lien du binaire de service.
morf_record_target_build(morfiot "morfIoT")

# --- Tests : boucle locale uniquement, aucun appareil reel ------------------
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
    foreach(t origin-check model integrations xsense xsense-local alerts)
        string(REPLACE "-" "_" tname "morfiot_${t}_test")
        add_executable(${tname} test/${t}-test.cpp)
        target_link_libraries(${tname} PRIVATE morfIoT::morfIoT)
        target_include_directories(${tname} PRIVATE src)
        add_test(NAME ${t} COMMAND ${tname})
    endforeach()
endif()
