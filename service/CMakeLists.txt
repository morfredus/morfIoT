# Demon de service morfIoT : execute la bibliotheque en tache de fond.
# Le binaire s'appelle « morfiot » (comme l'unite systemd et /opt/morfiot).
# La ressource est compilee dans l'executable : une bibliotheque statique la perdrait.
add_executable(morfiot main.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../ui/web.qrc)

target_link_libraries(morfiot PRIVATE morfIoT::morfIoT Qt6::Core)

if(MSVC)
    target_compile_options(morfiot PRIVATE /utf-8)
endif()

install(TARGETS morfiot RUNTIME DESTINATION bin)
