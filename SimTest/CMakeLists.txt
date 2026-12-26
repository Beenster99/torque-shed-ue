cmake_minimum_required(VERSION 3.16)
project(torque_sim_test CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(SIM ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Sim)
add_executable(sim_test sim_test.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp)
if(MSVC)
  target_compile_options(sim_test PRIVATE /W4)
else()
  target_compile_options(sim_test PRIVATE -Wall -Wextra -Wshadow=local -Werror=shadow=local)
endif()

add_executable(stop_test stop_test.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp)
if(MSVC)
  target_compile_options(stop_test PRIVATE /W4)
else()
  target_compile_options(stop_test PRIVATE -Wall -Wextra -Wshadow=local -Werror=shadow=local)
endif()

set(SOUND ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/TorqueAudio)
add_executable(sound_test sound_test.cpp ${SOUND}/RideSound.cpp ${SOUND}/EngineSynth.cpp)
target_include_directories(sound_test PRIVATE ${SOUND})
if(NOT MSVC)
  target_compile_options(sound_test PRIVATE -Wall -Wextra -Wshadow=local -Werror=shadow=local)
endif()

# [Sound Pack 1] The pack's squeals and distant bikes in the ride's sound, with before/after listening files.
add_executable(pack1_test pack1_test.cpp ${SOUND}/RideSound.cpp ${SOUND}/EngineSynth.cpp)
target_include_directories(pack1_test PRIVATE ${SOUND})
if(NOT MSVC)
  target_compile_options(pack1_test PRIVATE -Wall -Wextra -Wshadow=local -Werror=shadow=local)
endif()

set(COOP ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Coop)
add_executable(net_test net_test.cpp)
target_include_directories(net_test PRIVATE ${COOP})
target_compile_definitions(net_test PRIVATE TORQUE_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto")
if(NOT MSVC)
  target_compile_options(net_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow)
endif()

# The fitment system: assembles the Speed Twin from its sockets and runs the clearance checks.
set(FIT ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Fit)
add_executable(fit_test fit_test.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/Fitment.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(fit_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(fit_test PRIVATE /W4)
else()
  target_compile_options(fit_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The layout solver (the Godot game's BikeRig.solve): lays out every style's reference bike.
add_executable(layout_test layout_test.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${FIT}/BikeBody.cpp ${FIT}/BikeParts.cpp ${FIT}/BikeFrame.cpp ${FIT}/PartMesh.cpp)
target_include_directories(layout_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(layout_test PRIVATE /W4)
else()
  target_compile_options(layout_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# Opening the router's port (UPnP): the search, the router's description and the SOAP messages.
add_executable(upnp_test upnp_test.cpp)
target_include_directories(upnp_test PRIVATE ${COOP})
if(NOT MSVC)
  target_compile_options(upnp_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow)
endif()

# Geometry mode's fit (the Godot game's GeoGizmo and apply_geometry, plus finer control): checked
# against the real game's answers, then applied to every reference bike.
add_executable(geo_test geo_test.cpp ${FIT}/BikeGeometry.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${FIT}/BikeBody.cpp ${FIT}/BikeParts.cpp ${FIT}/BikeFrame.cpp ${FIT}/PartMesh.cpp)
target_include_directories(geo_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(geo_test PRIVATE /W4)
else()
  target_compile_options(geo_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# How a bike of catalogue parts rides (BikeBuild): checked against the real game's numbers.
add_executable(spec_test spec_test.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(spec_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(spec_test PRIVATE /W4)
else()
  target_compile_options(spec_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The dyno desk's tune (BikeBuild's tune rules and what a tune does): checked against the real game's.
add_executable(tune_test tune_test.cpp ${FIT}/BikeTune.cpp ${FIT}/BikeRideSpec.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(tune_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(tune_test PRIVATE /W4)
else()
  target_compile_options(tune_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The shed's sounds (Torque Shed's Sfx): the manifest and takes in Data/Audio/TS, the rules, the mixer.
add_executable(sfx_test sfx_test.cpp ${SOUND}/SfxMix.cpp ${SOUND}/SfxBank.cpp ${FIT}/FitJson.cpp)
target_include_directories(sfx_test PRIVATE ${SOUND} ${FIT})
target_compile_definitions(sfx_test PRIVATE TORQUE_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../Data")
if(MSVC)
  target_compile_options(sfx_test PRIVATE /W4)
else()
  target_compile_options(sfx_test PRIVATE -Wall -Wextra -Wshadow=local -Werror=shadow=local)
endif()

# The New bike configurator (the Godot game's BikeShop): checked against the real game's answers.
add_executable(shop_test shop_test.cpp ${FIT}/BikeShop.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(shop_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(shop_test PRIVATE /W4)
else()
  target_compile_options(shop_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The tank badge (the Godot game's BikeBadge): the logos' pictures, where the badge goes on the
# tank and the decal skins cut from it, checked against the real game's.
add_executable(badge_test badge_test.cpp ${FIT}/BikeBadge.cpp ${FIT}/BikeShop.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(badge_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(badge_test PRIVATE /W4)
else()
  target_compile_options(badge_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# Torque Shed's engine sound (EngineSynth): every kind of engine baked and ridden.
add_executable(engine_test engine_test.cpp ${SOUND}/EngineSynth.cpp ${SOUND}/RideSound.cpp)
target_include_directories(engine_test PRIVATE ${SOUND})
target_compile_definitions(engine_test PRIVATE TORQUE_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../Data")
if(MSVC)
  target_compile_options(engine_test PRIVATE /W4)
else()
  target_compile_options(engine_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow)
endif()

# Every style's stock bike ridden against the real bikes it stands for (0-60, 60-0, full-lean turn).
add_executable(realism_test realism_test.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(realism_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(realism_test PRIVATE /W4)
else()
  target_compile_options(realism_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The weather engine (live weather): presets, fades, roads that remember rain, and the live feeds' answers.
set(WEATHER ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Weather)
add_executable(weather_test weather_test.cpp ${WEATHER}/WeatherModel.cpp ${FIT}/FitJson.cpp)
target_include_directories(weather_test PRIVATE ${WEATHER} ${FIT})
if(MSVC)
  target_compile_options(weather_test PRIVATE /W4)
else()
  target_compile_options(weather_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The sky (skies plan): the light table, the sun through cloud, the air, the cloud layers, and the
# recorded days (Data/Sky/days) read as the live feed's answers.
add_executable(sky_test sky_test.cpp ${WEATHER}/SkyModel.cpp ${WEATHER}/StormSky.cpp ${WEATHER}/NightSky.cpp ${WEATHER}/WeatherModel.cpp ${FIT}/FitJson.cpp)
target_include_directories(sky_test PRIVATE ${WEATHER} ${FIT})
target_compile_definitions(sky_test PRIVATE TORQUE_SKY_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../Data/Sky")
if(MSVC)
  target_compile_options(sky_test PRIVATE /W4)
else()
  target_compile_options(sky_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# Reading the real world (Ride UK stage 1): the grid, the height tiles, cells stitched into a road
# graph and the ground's height, against the Godot game's answers on the same files.
set(WORLD ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/World)
set(DASH ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Dash)
add_executable(route_test route_test.cpp ${WORLD}/WorldRoute.cpp ${WORLD}/WorldRideStyle.cpp ${WORLD}/WorldRegion.cpp ${WORLD}/WorldGeo.cpp ${WORLD}/WorldFiles.cpp ${WORLD}/WorldSha256.cpp ${FIT}/FitJson.cpp)
target_include_directories(route_test PRIVATE ${WORLD} ${FIT})
target_compile_definitions(route_test PRIVATE TORQUE_ROUTE_PLACES="${CMAKE_CURRENT_SOURCE_DIR}/../Data/World/uk_places.tsv" TORQUE_ROUTE_FAMOUS="${CMAKE_CURRENT_SOURCE_DIR}/../Data/RideUK/famous_roads.json")
if(MSVC)
  target_compile_options(route_test PRIVATE /W4)
else()
  target_compile_options(route_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

add_executable(world_test world_test.cpp ${WORLD}/WorldGeo.cpp ${WORLD}/WorldFiles.cpp ${WORLD}/WorldSha256.cpp ${WORLD}/WorldInflate.cpp
  ${WORLD}/WorldImage.cpp ${WORLD}/HeightTiles.cpp ${WORLD}/WorldRegion.cpp ${WORLD}/WorldTerrain.cpp ${WORLD}/WorldZip.cpp ${WORLD}/CellStore.cpp
  ${WORLD}/WorldLoad.cpp ${WORLD}/WorldRide.cpp ${WORLD}/WorldRideScenery.cpp ${WORLD}/WorldTide.cpp ${WORLD}/WorldLevelCrossing.cpp ${WORLD}/WorldTrains.cpp ${WORLD}/WorldRidePlants.cpp ${WORLD}/WorldRideLife.cpp ${WORLD}/WorldRideSurface.cpp ${WORLD}/WorldRideRoadX.cpp ${WORLD}/WorldRidePlaces.cpp ${WORLD}/WorldRideTownLife.cpp ${WORLD}/WorldRideCarParks.cpp ${WORLD}/WorldRideDriveways.cpp ${WORLD}/WorldCircuits.cpp ${WORLD}/WorldRideCircuits.cpp ${WORLD}/WorldRideRoundabout.cpp ${WORLD}/WorldRideJunctions.cpp ${WORLD}/WorldRideWhole.cpp ${WORLD}/WorldRideWeld.cpp ${WORLD}/WorldRideDual.cpp ${WORLD}/WorldRideSigns.cpp ${WORLD}/WorldRideDirections.cpp ${WORLD}/WorldRideWater.cpp ${WORLD}/WorldRideSites.cpp ${WORLD}/WorldRideNav.cpp ${WORLD}/WorldRideFerry.cpp ${WORLD}/WorldRoam.cpp ${WORLD}/WorldRideDiary.cpp ${WORLD}/WorldCache.cpp ${WORLD}/WorldRideHero.cpp ${WORLD}/WorldRideFacts.cpp ${WORLD}/WorldRideProps.cpp ${WORLD}/WorldRideSkyline.cpp ${WORLD}/WorldRideFields.cpp ${WORLD}/WorldRideWild.cpp ${WORLD}/WorldRideBuildings.cpp ${WORLD}/WorldRideGardens.cpp ${WORLD}/WorldRideHouseFoot.cpp ${WORLD}/WorldRideEaves.cpp ${WORLD}/WorldRideChurches.cpp ${WORLD}/WorldRideWarehouses.cpp ${WORLD}/WorldRideHouseKit.cpp ${WORLD}/WorldRideFarms.cpp ${WORLD}/WorldRideVillage.cpp ${WORLD}/WorldRideCoast.cpp ${WORLD}/WorldRideOutlines.cpp ${WORLD}/WorldRideTowns.cpp ${WORLD}/WorldRideTowers.cpp ${WORLD}/WorldRideStyle.cpp ${WORLD}/WorldRoute.cpp ${WORLD}/WorldRouteMap.cpp ${WORLD}/WorldRoadLine.cpp ${WORLD}/WorldFerries.cpp ${FIT}/FitJson.cpp)
target_include_directories(world_test PRIVATE ${WORLD} ${FIT})
target_sources(world_test PRIVATE ${WORLD}/WorldRideForecourtKit.cpp ${WORLD}/WorldRideRoadside.cpp ${WORLD}/WorldRideBridgeKit.cpp ${WORLD}/WorldRideFastRoads.cpp ${WORLD}/WorldRideServices.cpp ${WORLD}/WorldRideCafes.cpp)   # [forecourts]
target_compile_definitions(world_test PRIVATE TORQUE_WORLD_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data/world" TORQUE_WORLD_TMP="${CMAKE_CURRENT_BINARY_DIR}" TORQUE_REPO_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../Data")
find_package(Threads REQUIRED)
target_link_libraries(world_test PRIVATE Threads::Threads)
if(MSVC)
  target_compile_options(world_test PRIVATE /W4)
else()
  target_compile_options(world_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()
# The same check the game runs with -TorqueWorldTest, from a desk with the real network (it shells out to curl).
if(NOT WIN32)
  add_executable(world_ride world_ride.cpp ${WORLD}/WorldGeo.cpp ${WORLD}/WorldFiles.cpp ${WORLD}/WorldSha256.cpp ${WORLD}/WorldInflate.cpp
    ${WORLD}/WorldImage.cpp ${WORLD}/HeightTiles.cpp ${WORLD}/WorldRegion.cpp ${WORLD}/WorldTerrain.cpp ${WORLD}/WorldZip.cpp ${WORLD}/CellStore.cpp
    ${WORLD}/WorldLoad.cpp ${WORLD}/WorldRide.cpp ${WORLD}/WorldRideScenery.cpp ${WORLD}/WorldTide.cpp ${WORLD}/WorldLevelCrossing.cpp ${WORLD}/WorldTrains.cpp ${WORLD}/WorldRidePlants.cpp ${WORLD}/WorldRideLife.cpp ${WORLD}/WorldRideSurface.cpp ${WORLD}/WorldRideRoadX.cpp ${WORLD}/WorldRidePlaces.cpp ${WORLD}/WorldRideTownLife.cpp ${WORLD}/WorldRideCarParks.cpp ${WORLD}/WorldRideDriveways.cpp ${WORLD}/WorldCircuits.cpp ${WORLD}/WorldRideCircuits.cpp ${WORLD}/WorldRideRoundabout.cpp ${WORLD}/WorldRideJunctions.cpp ${WORLD}/WorldRideWhole.cpp ${WORLD}/WorldRideWeld.cpp ${WORLD}/WorldRideDual.cpp ${WORLD}/WorldRideSigns.cpp ${WORLD}/WorldRideDirections.cpp ${WORLD}/WorldRideWater.cpp ${WORLD}/WorldRideSites.cpp ${WORLD}/WorldRideNav.cpp ${WORLD}/WorldRideFerry.cpp ${WORLD}/WorldRoam.cpp ${WORLD}/WorldRideDiary.cpp ${WORLD}/WorldCache.cpp ${WORLD}/WorldRideHero.cpp ${WORLD}/WorldRideFacts.cpp ${WORLD}/WorldRideProps.cpp ${WORLD}/WorldRideSkyline.cpp ${WORLD}/WorldRideFields.cpp ${WORLD}/WorldRideWild.cpp ${WORLD}/WorldRideBuildings.cpp ${WORLD}/WorldRideGardens.cpp ${WORLD}/WorldRideHouseFoot.cpp ${WORLD}/WorldRideEaves.cpp ${WORLD}/WorldRideChurches.cpp ${WORLD}/WorldRideWarehouses.cpp ${WORLD}/WorldRideHouseKit.cpp ${WORLD}/WorldRideFarms.cpp ${WORLD}/WorldRideVillage.cpp ${WORLD}/WorldRideCoast.cpp ${WORLD}/WorldRideOutlines.cpp ${WORLD}/WorldRideTowns.cpp ${WORLD}/WorldRideTowers.cpp ${WORLD}/WorldRideStyle.cpp ${WORLD}/WorldRoute.cpp ${WORLD}/WorldRouteMap.cpp ${WORLD}/WorldRoadLine.cpp ${WORLD}/WorldFerries.cpp ${FIT}/FitJson.cpp
    ${DASH}/TftMap.cpp ${DASH}/TftMapFill.cpp ${DASH}/TftPlannerMap.cpp)
  target_include_directories(world_ride PRIVATE ${WORLD} ${FIT} ${WORLD}/..)
target_sources(world_ride PRIVATE ${WORLD}/WorldRideForecourtKit.cpp ${WORLD}/WorldRideRoadside.cpp ${WORLD}/WorldRideBridgeKit.cpp ${WORLD}/WorldRideFastRoads.cpp ${WORLD}/WorldRideServices.cpp ${WORLD}/WorldRideCafes.cpp)   # [forecourts]
target_sources(world_ride PRIVATE rules_dump.cpp)   # [road rulebook stage 2]
target_sources(world_ride PRIVATE traffic_ride.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Traffic/BikerBrain.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Traffic/TrafficCore.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Traffic/TrafficRoads.cpp)   # [AI traffic]
target_include_directories(world_ride PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Traffic)
  target_compile_definitions(world_ride PRIVATE TORQUE_HEIGHT_MEMORY=1200 TORQUE_SIMTEST="${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(world_ride PRIVATE Threads::Threads)
  target_compile_options(world_ride PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The shed radio's stream decoder (Icecast MP3 + song titles, minimp3), and dropping stations quickly.
add_executable(radio_test radio_test.cpp ${SOUND}/RadioStream.cpp)
target_include_directories(radio_test PRIVATE ${SOUND})
target_compile_definitions(radio_test PRIVATE TORQUE_SIMTEST="${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
  target_compile_options(radio_test PRIVATE /W4)
else()
  target_compile_options(radio_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow)
endif()

# The TFT screens and the sat nav's map (plain C++ draw lists): every shape, view and design drawn and checked.
# tft_test <dir> also writes each one as an SVG; Tools/tft_sheets.js makes picture sheets of them.
set(DASH ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Dash)
add_executable(tft_test tft_test.cpp ${DASH}/TftScreen.cpp ${DASH}/TftMap.cpp)
target_include_directories(tft_test PRIVATE ${DASH})
if(MSVC)
  target_compile_options(tft_test PRIVATE /W4)
else()
  target_compile_options(tft_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# Ride modes, the TFT's menu and the rider aids coming with the dash (no ECU parts).
add_executable(modes_test modes_test.cpp ${SIM}/RideModes.cpp ${DASH}/TftMenu.cpp ${DASH}/TftScreen.cpp ${DASH}/TftMap.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp
  ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(modes_test PRIVATE ${SIM} ${FIT} ${DASH})
if(MSVC)
  target_compile_options(modes_test PRIVATE /W4)
else()
  target_compile_options(modes_test PRIVATE -Wall -Wextra -Wshadow=local -Werror=shadow=local)
endif()
# Writes a dash unit's shapes for Tools/dash_pictures.py (a picture of the unit without the engine).
add_executable(dash_dump dash_dump.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${FIT}/BikeBody.cpp ${FIT}/BikeParts.cpp ${FIT}/BikeFrame.cpp ${FIT}/PartMesh.cpp)
target_include_directories(dash_dump PRIVATE ${FIT} ${SIM})

# [bikes v2] The Bike Models V2 bikes on show (Data/BikesV2): each loads with the game's glb reader.
add_executable(bikesv2_test bikesv2_test.cpp ${FIT}/FitJson.cpp ${FIT}/PartMesh.cpp)
target_include_directories(bikesv2_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(bikesv2_test PRIVATE /W4)
else()
  target_compile_options(bikesv2_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# Decals (the decals plan): a part's decals as text, the skin under each, mirror twins, arches.
add_executable(decal_test decal_test.cpp ${FIT}/BikeDecal.cpp)
target_include_directories(decal_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(decal_test PRIVATE /W4)
else()
  target_compile_options(decal_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# [bikes v2] Every V2 bike in the catalogue laid out, fitted from its own files and given its riding spec.
add_executable(v2fit_test v2fit_test.cpp ${FIT}/BikeShop.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp ${FIT}/BikeBody.cpp ${FIT}/BikeParts.cpp ${FIT}/BikeFrame.cpp ${FIT}/PartMesh.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(v2fit_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(v2fit_test PRIVATE /W4)
else()
  target_compile_options(v2fit_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# [common parts] every common part on every V2 bike it suits
add_executable(mirror_test mirror_test.cpp)
target_include_directories(mirror_test PRIVATE ${FIT})
if(MSVC)
  target_compile_options(mirror_test PRIVATE /W4)
else()
  target_compile_options(mirror_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()
add_executable(commonparts_test commonparts_test.cpp ${FIT}/BikeShop.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp ${FIT}/BikeBody.cpp ${FIT}/BikeParts.cpp ${FIT}/BikeFrame.cpp ${FIT}/PartMesh.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(commonparts_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(commonparts_test PRIVATE /W4)
else()
  target_compile_options(commonparts_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# [ride awards] The end-of-ride stats counted from riding, and the vote's scoring and podium.
add_executable(awards_test awards_test.cpp)
target_include_directories(awards_test PRIVATE ${COOP})
if(NOT MSVC)
  target_compile_options(awards_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow)
endif()

# How quickly each V2 bike flicks from side to side, as through a chicane (a measurement, not pass/fail).
add_executable(handling_test handling_test.cpp ${FIT}/BikeShop.cpp ${FIT}/BikeRideSpec.cpp ${FIT}/BikeTune.cpp ${FIT}/BikeBody.cpp ${FIT}/BikeParts.cpp ${FIT}/BikeFrame.cpp ${FIT}/PartMesh.cpp ${SIM}/BikeSim.cpp ${SIM}/BikeContacts.cpp ${SIM}/BikeHeat.cpp ${FIT}/FitJson.cpp ${FIT}/PartsDb.cpp ${FIT}/BikeLayout.cpp ${SIM}/TyreModel.cpp ${SIM}/BikeSpec.cpp)
target_include_directories(handling_test PRIVATE ${FIT} ${SIM})
if(MSVC)
  target_compile_options(handling_test PRIVATE /W4)
else()
  target_compile_options(handling_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# [level crossings] Every type's layout checked; lx_test out.json writes them for Tools/props/render_lx_sheet.py.
set(LXWORLD ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/World)
add_executable(lx_test lx_test.cpp ${LXWORLD}/WorldLevelCrossing.cpp ${LXWORLD}/WorldGeo.cpp)
target_include_directories(lx_test PRIVATE ${LXWORLD})
if(MSVC)
  target_compile_options(lx_test PRIVATE /W4)
else()
  target_compile_options(lx_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# The 3D preview windows' photo studio (Shed/TorqueStudioRig.h, TorqueStudio.cpp): the rig's lighting
# ratios and exposure, the exposure meter, and that every preview capture is shut off from the game's
# own lighting and post-processing (beenster, build 171: "should not be affected by exposure/daylight").
add_executable(studio_test studio_test.cpp)
target_include_directories(studio_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Shed)
target_compile_definitions(studio_test PRIVATE TORQUE_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto")
if(MSVC)
  target_compile_options(studio_test PRIVATE /W4)
else()
  target_compile_options(studio_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow)
endif()

# [birds] Ride UK's wild birds (World/WorldRideBirds): out of the hedges now and then, none at night, the same on every co-op machine.
add_executable(bird_test bird_test.cpp ${WORLD}/WorldRideBirds.cpp)
target_include_directories(bird_test PRIVATE ${WORLD})
if(MSVC)
  target_compile_options(bird_test PRIVATE /W4)
else()
  target_compile_options(bird_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# [AI traffic] The traffic's core (Traffic/TrafficCore.h) on made-up roads: lanes, gaps, paces, the settings, the cap,
# a biker's brain, co-op snapshots.
set(TRAFFIC ${CMAKE_CURRENT_SOURCE_DIR}/../Source/TorqueShedProto/Traffic)
add_executable(traffic_test traffic_test.cpp ${TRAFFIC}/TrafficCore.cpp ${TRAFFIC}/TrafficLooks.cpp ${TRAFFIC}/../Fit/FitJson.cpp)
target_include_directories(traffic_test PRIVATE ${TRAFFIC} ${TRAFFIC}/..)
target_compile_definitions(traffic_test PRIVATE TORQUE_SIMTEST="${CMAKE_CURRENT_SOURCE_DIR}")   # [stage 5] (traffic.json)
if(MSVC)
  target_compile_options(traffic_test PRIVATE /W4)
else()
  target_compile_options(traffic_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow -Wconversion -Wno-sign-conversion)
endif()

# [AI traffic, stage 6] The AI bikers' riding: overtaking, filtering, never riding with the player, nods and waves.
add_executable(biker_test biker_test.cpp ${TRAFFIC}/BikerBrain.cpp ${TRAFFIC}/TrafficCore.cpp)
target_include_directories(biker_test PRIVATE ${TRAFFIC})
if(MSVC)
  target_compile_options(biker_test PRIVATE /W4)
else()
  target_compile_options(biker_test PRIVATE -Wall -Wextra -Wshadow -Werror=shadow)
endif()
