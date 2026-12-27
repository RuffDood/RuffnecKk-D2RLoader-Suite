set(RUFFNECKK_SUITE_PLUGIN_DIRECTORIES
    item-durability
    ethereal-item-rules
    repair-costs-cap
    vendor-stock-refresh
    potion-auto-pickup
    mass-identify
    instant-mercenary-auras
    cube-quick-move
    equipped-item-to-cube
    prevent-merc-death-in-town
    bulk-currency-deposit
    remote-stash
    floating-damage
    burn-damage-fix
    larzuk-sockets
    bulk-skill-point-allocation
    progressive-affixes
    cast-triggers
    doll-explosion
    armageddon-hurricane-ctc-fix
    resistance-floor
    extended-act-level-ids
    isc12
    mapsense
    playerx-scaling-tweaks
    shared-waypoints
    terror-zone-chests
    charm-aura-trigger-fix
    expanded-critical-strike
    quest-shortcuts
)

foreach(plugin_directory IN LISTS RUFFNECKK_SUITE_PLUGIN_DIRECTORIES)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${plugin_directory}/CMakeLists.txt")
        add_subdirectory("${plugin_directory}")
    else()
        message(STATUS "Suite component pending: ${plugin_directory}")
    endif()
endforeach()
