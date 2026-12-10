# Common json files are shared between Linux and WINE.
# This is because FEX can emulate all of WINE and would need the same configs.
file(GLOB COMMON_CONFIG_SOURCES CONFIGURE_DEPENDS Common/*.json)

# Any application configuration json file gets installed
foreach(CONFIG_SRC ${COMMON_CONFIG_SOURCES})
  install(FILES ${COMMON_CONFIG_SOURCES}
    DESTINATION share/fex-emu/AppConfig/
    COMPONENT Runtime)
endforeach()

if (NOT MINGW)
  # Linux only configs because WINE won't ever execute them.
  file(GLOB LINUX_CONFIG_SOURCES CONFIGURE_DEPENDS Linux/*.json)
  install(FILES ${LINUX_CONFIG_SOURCES}
    DESTINATION share/fex-emu/AppConfig/
    COMPONENT Runtime)
endif()
