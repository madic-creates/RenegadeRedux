include(cmake/TestHelpers.cmake)

# Build the registered test executables without building the game or tool apps.
add_custom_target(w3d_tests)

# Compile the Vulkan shaders too: a GLSL error otherwise only shows up when the game is built.
if(TARGET ww3d2_shaders)
    add_dependencies(w3d_tests ww3d2_shaders)
endif()

set(code_dir "${PROJECT_SOURCE_DIR}/Code")

# WWAudio links ww3d2, whose sources still use Win32 APIs (process.h, mmsystem.h,
# window handles), so this test only builds on Windows.
if(WIN32)
    w3d_add_test(wwaudio_lifetime_tests
        SOURCES WWAudio/WWAudioLifetimeTests.cpp
        LIBRARIES wwaudio ww3d2 wwdebug wwlib wwmath wwphys wwsaveload wwcommon version winmm)

    w3d_add_test(ww3d2_screenshot_api_tests
        SOURCES ww3d2/ScreenshotApiTests.cpp
        LIBRARIES wwcommon wwdebug wwlib wwmath wwsaveload ww3d2 wwaudio)

    w3d_add_test(ww3d2_emitter_serialization_tests
        SOURCES ww3d2/EmitterSerializationTests.cpp
        LIBRARIES wwcommon wwdebug wwlib wwmath wwsaveload ww3d2 wwaudio)

    w3d_add_test(ww3d2_framegrab_tests
        SOURCES ww3d2/FrameGrabTests.cpp "${code_dir}/ww3d2/framgrab.cpp"
        LIBRARIES wwcommon vfw32 winmm)
endif()

# Keep this target independent of wwlib so Linux can exercise the message pump
# before the entire library is portable.
w3d_add_test(wwlib_msgloop_tests
    SOURCES wwlib/MessageLoopTests.cpp "${code_dir}/wwlib/msgloop.cpp")
target_include_directories(wwlib_msgloop_tests PRIVATE "${code_dir}/wwlib")
target_compile_features(wwlib_msgloop_tests PRIVATE cxx_std_20)
if(W3D_BUILD_OPTION_SDL3)
    target_link_libraries(wwlib_msgloop_tests PRIVATE SDL3::SDL3-shared)
else()
    target_link_libraries(wwlib_msgloop_tests PRIVATE user32)
endif()
set_tests_properties(wwlib_msgloop_tests PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy"
    TIMEOUT 10)
if(W3D_BUILD_OPTION_SDL3 AND WIN32)
    set_tests_properties(wwlib_msgloop_tests PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:SDL3::SDL3-shared>")
endif()

w3d_add_test(wwlib_mempool_tests
    SOURCES wwlib/MempoolTests.cpp
    LIBRARIES wwlib wwdebug wwcommon)
target_include_directories(wwlib_mempool_tests PRIVATE "${code_dir}/wwlib")

w3d_add_test(wwlib_chunk_micro_read_tests
    SOURCES wwlib/ChunkMicroReadTests.cpp
    LIBRARIES wwlib wwdebug wwcommon)
target_include_directories(wwlib_chunk_micro_read_tests PRIVATE "${code_dir}/wwlib")

w3d_add_test(wwlib_random_seed_tests
    SOURCES wwlib/RandomSeedTests.cpp
    LIBRARIES wwlib wwdebug wwcommon)
target_include_directories(wwlib_random_seed_tests PRIVATE "${code_dir}/wwlib")

w3d_add_test(wwlib_thread_start_tests
    SOURCES wwlib/ThreadStartTests.cpp
    LIBRARIES wwlib wwdebug wwcommon)
target_include_directories(wwlib_thread_start_tests PRIVATE "${code_dir}/wwlib")
set_tests_properties(wwlib_thread_start_tests PROPERTIES TIMEOUT 30)

w3d_add_test(wwlib_vector_preallocated_tests
    SOURCES wwlib/VectorPreallocatedTests.cpp
    LIBRARIES wwlib wwdebug wwcommon)
target_include_directories(wwlib_vector_preallocated_tests PRIVATE "${code_dir}/wwlib")

# Header-only part of the Vulkan renderer, portable.
w3d_add_test(ww3d2_light_ray_mode_tests
    SOURCES ww3d2/LightRayModeTests.cpp)
target_include_directories(ww3d2_light_ray_mode_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_ceiling_fixture_tests
    SOURCES ww3d2/CeilingFixtureTests.cpp)
target_include_directories(ww3d2_ceiling_fixture_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_emissive_pick_tests
    SOURCES ww3d2/EmissivePickTests.cpp)
target_include_directories(ww3d2_emissive_pick_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_boundary_clear_tests
    SOURCES ww3d2/BoundaryClearTests.cpp)
target_include_directories(ww3d2_boundary_clear_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_soft_particle_tests
    SOURCES ww3d2/SoftParticleTests.cpp)
target_include_directories(ww3d2_soft_particle_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_particle_light_tests
    SOURCES ww3d2/ParticleLightTests.cpp)
target_include_directories(ww3d2_particle_light_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_volumetric_quality_tests
    SOURCES ww3d2/VolumetricQualityTests.cpp)
target_include_directories(ww3d2_volumetric_quality_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_shadow_fog_tests
    SOURCES ww3d2/ShadowFogTests.cpp)
target_include_directories(ww3d2_shadow_fog_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_instance_mask_tests
    SOURCES ww3d2/RtInstanceMaskTests.cpp)
target_include_directories(ww3d2_rt_instance_mask_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_tree_types_tests
    SOURCES ww3d2/TreeTypesTests.cpp)
target_include_directories(ww3d2_tree_types_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_filmic_tests
    SOURCES ww3d2/FilmicTests.cpp)
target_include_directories(ww3d2_filmic_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_level_look_tests
    SOURCES ww3d2/LevelLookTests.cpp)
target_include_directories(ww3d2_level_look_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Relit world: per-level blend and gain, overrides, relight constants with the option off (vk_relit_world.h, portable header).
w3d_add_test(ww3d2_relit_world_tests
    SOURCES ww3d2/RelitWorldTests.cpp)
target_include_directories(ww3d2_relit_world_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Light probes: L1 SH, trilinear lookup with validity and normal weights, brick grid cap, cache format (rhi_light_probes.h, portable).
w3d_add_test(ww3d2_light_probe_tests
    SOURCES ww3d2/LightProbeTests.cpp)
target_include_directories(ww3d2_light_probe_tests PRIVATE "${code_dir}/ww3d2/rhi" "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_defaults_tests
    SOURCES ww3d2/RtDefaultsTests.cpp)
target_include_directories(ww3d2_rt_defaults_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_accumulate_tests
    SOURCES ww3d2/RtAccumulateTests.cpp)
target_include_directories(ww3d2_rt_accumulate_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_relight_exposure_tests
    SOURCES ww3d2/RtRelightExposureTests.cpp)
target_include_directories(ww3d2_rt_relight_exposure_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_blas_batch_tests
    SOURCES ww3d2/RtBlasBatchTests.cpp)
target_include_directories(ww3d2_rt_blas_batch_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_skin_refit_tests
    SOURCES ww3d2/RtSkinRefitTests.cpp)
target_include_directories(ww3d2_rt_skin_refit_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_allocator_flags_tests
    SOURCES ww3d2/AllocatorFlagsTests.cpp)
target_include_directories(ww3d2_allocator_flags_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_upscale_usage_tests
    SOURCES ww3d2/UpscaleUsageTests.cpp)
target_include_directories(ww3d2_upscale_usage_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_instance_extensions_tests
    SOURCES ww3d2/InstanceExtensionsTests.cpp)
target_include_directories(ww3d2_instance_extensions_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_static_buffer_tests
    SOURCES ww3d2/StaticBufferTests.cpp)
target_include_directories(ww3d2_static_buffer_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_clouds_tests
    SOURCES ww3d2/CloudsTests.cpp)
target_include_directories(ww3d2_clouds_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_dazzle_halo_tests
    SOURCES ww3d2/DazzleHaloTests.cpp)
target_include_directories(ww3d2_dazzle_halo_tests PRIVATE "${code_dir}/ww3d2")

w3d_add_test(ww3d2_haze_tests
    SOURCES ww3d2/HazeTests.cpp)
target_include_directories(ww3d2_haze_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_sun_shaft_tests
    SOURCES ww3d2/SunShaftTests.cpp)
target_include_directories(ww3d2_sun_shaft_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_smoke_time_tests
    SOURCES ww3d2/SmokeTimeTests.cpp)
target_include_directories(ww3d2_smoke_time_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_smoke_half_tests
    SOURCES ww3d2/SmokeHalfTests.cpp)
target_include_directories(ww3d2_smoke_half_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_targets_tests
    SOURCES ww3d2/RtTargetsTests.cpp)
target_include_directories(ww3d2_rt_targets_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_smoke_tiles_tests
    SOURCES ww3d2/SmokeTilesTests.cpp)
target_include_directories(ww3d2_smoke_tiles_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_smoke_flash_shadow_tests
    SOURCES ww3d2/SmokeFlashShadowTests.cpp)
target_include_directories(ww3d2_smoke_flash_shadow_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_smoke_sun_tests
    SOURCES ww3d2/SmokeSunTests.cpp)
target_include_directories(ww3d2_smoke_sun_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_smoke_blue_noise_tests
    SOURCES ww3d2/SmokeBlueNoiseTests.cpp)
target_include_directories(ww3d2_smoke_blue_noise_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_residency_tests
    SOURCES ww3d2/RtResidencyTests.cpp)
target_include_directories(ww3d2_rt_residency_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_rt_mover_tests
    SOURCES ww3d2/RtMoverTests.cpp)
target_include_directories(ww3d2_rt_mover_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_wave_time_tests
    SOURCES ww3d2/WaveTimeTests.cpp)
target_include_directories(ww3d2_wave_time_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_grass_budget_tests
    SOURCES ww3d2/GrassBudgetTests.cpp)
target_include_directories(ww3d2_grass_budget_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_grass_foot_tests
    SOURCES ww3d2/GrassFootTests.cpp)
target_include_directories(ww3d2_grass_foot_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_tib_shadow_tests
    SOURCES ww3d2/TibShadowTests.cpp)
target_include_directories(ww3d2_tib_shadow_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_tessellation_support_tests
    SOURCES ww3d2/TessellationSupportTests.cpp)
target_include_directories(ww3d2_tessellation_support_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Rock displaced by its relief (RockDisplacement, vk_displace.h; header only, portable).
w3d_add_test(ww3d2_displace_tests
    SOURCES ww3d2/DisplaceTests.cpp)
target_include_directories(ww3d2_displace_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Which rock draws the rock shader takes (vk_rock_layer.h; header only, portable).
w3d_add_test(ww3d2_rock_layer_tests
    SOURCES ww3d2/RockLayerTests.cpp)
target_include_directories(ww3d2_rock_layer_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Terrain mapping: ground pictures, their size on flat ground, steep sides and layer edges (vk_terrain.h; header only, portable).
w3d_add_test(ww3d2_terrain_tests
    SOURCES ww3d2/TerrainTests.cpp)
target_include_directories(ww3d2_terrain_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Skin shading: softened light, the sun's scattered band, RT terms and the materials.txt skin column (vk_skin.h,
# hdmaterial_line.h; header only, portable).
w3d_add_test(ww3d2_skin_tests
    SOURCES ww3d2/SkinTests.cpp)
target_include_directories(ww3d2_skin_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan" "${code_dir}/ww3d2")

# Glass reflection: the sky and the sun's glint in glass texels of the material maps, and the materials.txt glass column
# (vk_glass.h, hdmaterial_line.h; header only, portable).
w3d_add_test(ww3d2_glass_tests
    SOURCES ww3d2/GlassTests.cpp)
target_include_directories(ww3d2_glass_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan" "${code_dir}/ww3d2")

# Procedural scatter placement (geometry probe, header only, portable).
w3d_add_test(ww3d2_scatter_place_tests
    SOURCES ww3d2/ScatterPlaceTests.cpp)
target_include_directories(ww3d2_scatter_place_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Fire particle group seeds (header only, portable).
w3d_add_test(ww3d2_fire_group_seed_tests
    SOURCES ww3d2/FireGroupSeedTests.cpp)
target_include_directories(ww3d2_fire_group_seed_tests PRIVATE "${code_dir}/ww3d2")

w3d_add_test(ww3d2_smoke_emitter_name_tests
    SOURCES ww3d2/SmokeEmitterNameTests.cpp)
target_include_directories(ww3d2_smoke_emitter_name_tests PRIVATE "${code_dir}/ww3d2")

# Enhancement options table (portable, no Vulkan).
w3d_add_test(ww3d2_enhancement_table_tests
    SOURCES ww3d2/EnhancementTableTests.cpp)
target_include_directories(ww3d2_enhancement_table_tests PRIVATE "${code_dir}/ww3d2/rhi")

# HD cutscene movies: where the setup's upscaled copy of a movie is looked for (portable, header only).
w3d_add_test(binkmovie_hd_movie_tests
    SOURCES BinkMovie/HDMovieTests.cpp)
target_include_directories(binkmovie_hd_movie_tests PRIVATE "${code_dir}/BinkMovie")

# Sharp HUD text: atlas layout of the TrueType glyphs for the bitmap fonts (portable, header only).
w3d_add_test(ww3d2_sharp_font_tests
    SOURCES ww3d2/SharpFontTests.cpp)
target_include_directories(ww3d2_sharp_font_tests PRIVATE "${code_dir}/ww3d2")

# Dark rim around in-game sentence text (portable, header only).
w3d_add_test(ww3d2_sentence_rim_tests
    SOURCES ww3d2/SentenceRimTests.cpp)
target_include_directories(ww3d2_sentence_rim_tests PRIVATE "${code_dir}/ww3d2")

# Live graphics options: option snapshot and rebuild set (portable, no Vulkan).
w3d_add_test(ww3d2_live_options_tests
    SOURCES ww3d2/LiveOptionsTests.cpp)
target_include_directories(ww3d2_live_options_tests PRIVATE "${code_dir}/ww3d2/rhi")

# Environment overrides read once (portable, no Vulkan).
w3d_add_test(ww3d2_env_once_tests
    SOURCES ww3d2/EnvOnceTests.cpp)
target_include_directories(ww3d2_env_once_tests PRIVATE "${code_dir}/ww3d2/rhi")

w3d_add_test(ww3d2_draw_perf_tests
    SOURCES ww3d2/DrawPerfTests.cpp)
target_include_directories(ww3d2_draw_perf_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_weld_normals_tests
    SOURCES ww3d2/WeldNormalsTests.cpp)
target_include_directories(ww3d2_weld_normals_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_draw_state_tests
    SOURCES ww3d2/DrawStateTests.cpp)
target_include_directories(ww3d2_draw_state_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_pipeline_manifest_tests
    SOURCES ww3d2/PipelineManifestTests.cpp)
target_include_directories(ww3d2_pipeline_manifest_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# The shipped default pipeline manifest parses and covers the default settings' pipeline kinds.
w3d_add_test(ww3d2_shipped_manifest_tests
    SOURCES ww3d2/ShippedManifestTests.cpp)
target_include_directories(ww3d2_shipped_manifest_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")
target_compile_definitions(ww3d2_shipped_manifest_tests PRIVATE
    SHIPPED_MANIFEST_PATH="${PROJECT_SOURCE_DIR}/setup/installer/files/vk_pipeline_manifest_default.txt")

w3d_add_test(ww3d2_prebuild_claims_tests
    SOURCES ww3d2/PrebuildClaimsTests.cpp)
target_include_directories(ww3d2_prebuild_claims_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_background_job_tests
    SOURCES ww3d2/BackgroundJobTests.cpp)
target_include_directories(ww3d2_background_job_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Sun test choice of PhysClass (header only, portable).
w3d_add_test(wwphys_sun_test_tests
    SOURCES wwphys/SunTestTests.cpp)
target_include_directories(wwphys_sun_test_tests PRIVATE "${code_dir}/wwphys")

if(TARGET wwconfig_qt_widgets OR TARGET wdump_qt_widgets OR TARGET w3dview_qt_widgets)
    find_package(Qt6 ${W3D_QT_MIN_VERSION} COMPONENTS Test REQUIRED)
endif()

if(TARGET wwconfig_qt_widgets)
    w3d_add_test(wwconfig_qt_settings_tests
        SOURCES Tools/WWConfigQt/SettingsPageTests.cpp
        LIBRARIES wwconfig_qt_widgets
        ARGS -o -,txt)
    w3d_configure_qt_test(wwconfig_qt_settings_tests)
    w3d_add_designer_test(wwconfig_qt_designer_forms wwconfig_qt_widgets)
endif()

if(TARGET wdump_qt_widgets)
    w3d_add_test(wdump_qt_window_tests
        SOURCES Tools/WDumpQt/MainWindowTests.cpp
        LIBRARIES wdump_qt_widgets
        ARGS -o -,txt)
    w3d_configure_qt_test(wdump_qt_window_tests)
    w3d_add_designer_test(wdump_qt_designer_forms wdump_qt_widgets)
endif()

if(TARGET w3dview_qt_widgets)
    include(cmake/W3DViewQtTests.cmake)
endif()

# Python tools (stdlib only, run with -I like the tools themselves).
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME rendiff_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/render/test_rendiff.py")
    if(NOT WIN32)
        # tools/linux/rrtest.py uses flock and Proton: Linux only.
        add_test(NAME rrtest_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_rrtest.py")
        add_test(NAME split_video_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_split_video.py")
    endif()
    # docs/COMPARISON.md and docs/comparison.html against their shot list and pictures.
    add_test(NAME comparison_pages_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_comparison_pages.py")
    # setup/hd/build_detail.py (numpy, as the HD generator; skipped where numpy is missing).
    add_test(NAME build_detail_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_build_detail.py")
    # setup/hd/hd_meshes.py (smooth vehicle meshes; numpy, skipped where numpy is missing).
    add_test(NAME hd_meshes_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_hd_meshes.py")
    # setup/hd/hd_materials.py name rules (in step with vk_detail.h) and make_hd's material-only remake.
    add_test(NAME hd_materials_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_hd_materials.py")
    # setup/hd/hd_height.py (generated height and normal maps; numpy and Pillow, skipped where they are missing).
    add_test(NAME hd_height_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_hd_height.py")
    # setup/hd/make_hd.py (upscaler model per texture class; numpy and Pillow, skipped where they are missing).
    add_test(NAME make_hd_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_make_hd.py")
    # setup/sizes.json and setup/installer/tools/sizes.py (disk sizes the setup shows for its options).
    add_test(NAME setup_sizes_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_setup_sizes.py")
    # setup/hd/make_movies.py (HD cutscene movies) and the moviehd tool: end to end with a synthetic movie and a stand-in
    # upscaler when moviehd is built and the ffmpeg command line is there, else only the helpers.
    if(TARGET moviehd)
        add_test(NAME make_movies_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_make_movies.py" $<TARGET_FILE:moviehd>)
        add_dependencies(w3d_tests moviehd)
    else()
        add_test(NAME make_movies_tests COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/linux/test_make_movies.py")
    endif()
endif()

w3d_add_test(ww3d2_shadow_map_tests
    SOURCES ww3d2/ShadowMapTests.cpp)
target_include_directories(ww3d2_shadow_map_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_ssao_tests
    SOURCES ww3d2/SsaoTests.cpp)
target_include_directories(ww3d2_ssao_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_contact_shadow_tests
    SOURCES ww3d2/ContactShadowTests.cpp)
target_include_directories(ww3d2_contact_shadow_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_headlight_tests
    SOURCES ww3d2/HeadlightTests.cpp)
target_include_directories(ww3d2_headlight_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan" "${code_dir}/ww3d2/rhi")

# Eye adaptation: histogram window, target exposure and easing (vk_eye_adapt.h, portable header).
w3d_add_test(ww3d2_eye_adapt_tests
    SOURCES ww3d2/EyeAdaptTests.cpp)
target_include_directories(ww3d2_eye_adapt_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan" "${code_dir}/ww3d2/rhi")

# Vehicle dirt: height gradient, fade end, ground colour, strength, exclusions (portable, header only).
w3d_add_test(ww3d2_vehicle_dirt_tests
    SOURCES ww3d2/VehicleDirtTests.cpp)
target_include_directories(ww3d2_vehicle_dirt_tests PRIVATE "${code_dir}/ww3d2/rhi")

# Per-object motion blur decisions and weights (portable, header only).
w3d_add_test(ww3d2_post_effects_tests
    SOURCES ww3d2/PostEffectsTests.cpp)
target_include_directories(ww3d2_post_effects_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan" "${code_dir}/ww3d2/rhi")

# Lasting impact craters: which blasts leave one, its size and the ground's profile in it (portable, header only).
w3d_add_test(ww3d2_impact_crater_tests
    SOURCES ww3d2/ImpactCraterTests.cpp)
target_include_directories(ww3d2_impact_crater_tests PRIVATE "${code_dir}/ww3d2/rhi")

# Glinting bare metal at fresh bullet holes: where, how long, how strong, the option row (portable, header only).
w3d_add_test(ww3d2_metal_glint_tests
    SOURCES ww3d2/MetalGlintTests.cpp)
target_include_directories(ww3d2_metal_glint_tests PRIVATE "${code_dir}/ww3d2/rhi")

# New marks (bullet holes) and the upscalers' history: how long and where they ask for the current picture (portable, header only).
w3d_add_test(ww3d2_trace_fresh_tests
    SOURCES ww3d2/TraceFreshTests.cpp)
target_include_directories(ww3d2_trace_fresh_tests PRIVATE "${code_dir}/ww3d2/rhi")

# Ambient life: dust per ground and speed, sparks on metal, wind drift, birds (portable, header only).
w3d_add_test(ww3d2_ambient_life_tests
    SOURCES ww3d2/AmbientLifeTests.cpp)
target_include_directories(ww3d2_ambient_life_tests PRIVATE "${code_dir}/ww3d2/rhi")

# Impact effects: package per surface, scale by weapon and distance, limits, the ring on water (portable, header only).
w3d_add_test(ww3d2_impact_effects_tests
    SOURCES ww3d2/ImpactEffectsTests.cpp)
target_include_directories(ww3d2_impact_effects_tests PRIVATE "${code_dir}/ww3d2/rhi")

w3d_add_test(ww3d2_sharpen_tests
    SOURCES ww3d2/SharpenTests.cpp)
target_include_directories(ww3d2_sharpen_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Header-only decision of the Commando DataSafe tamper report, portable.
w3d_add_test(commando_datasafe_fault_tests
    SOURCES Commando/DataSafeFaultTests.cpp)
target_include_directories(commando_datasafe_fault_tests PRIVATE "${code_dir}/Commando")

# Snapshot diff behind OPENW3D_DATASAFE_LOG (which data safe entry changed behind the safe's back), portable.
w3d_add_test(commando_datasafe_debug_tests
    SOURCES Commando/DataSafeDebugTests.cpp)
target_include_directories(commando_datasafe_debug_tests PRIVATE "${code_dir}/Commando")

# Which movies play at game start (capture/bench runs skip the intro), header-only, portable.
w3d_add_test(commando_startup_movies_tests
    SOURCES Commando/StartupMoviesTests.cpp)
target_include_directories(commando_startup_movies_tests PRIVATE "${code_dir}/Commando")

# Where capture runs put the player and when it counts as fallen out of the map, header-only, portable.
w3d_add_test(commando_capture_star_tests
    SOURCES Commando/CaptureStarTests.cpp)
target_include_directories(commando_capture_star_tests PRIVATE "${code_dir}/Commando")

# The paced scene of the capture harness for an outside recorder, header-only, portable.
w3d_add_test(commando_capture_record_tests
    SOURCES Commando/CaptureRecordTests.cpp)
target_include_directories(commando_capture_record_tests PRIVATE "${code_dir}/Commando")

# The camera path of a recorded scene, header-only, portable.
w3d_add_test(commando_capture_path_tests
    SOURCES Commando/CapturePathTests.cpp)
target_include_directories(commando_capture_path_tests PRIVATE "${code_dir}/Commando")

# The script screen fades of the capture harness, header-only, portable.
w3d_add_test(commando_capture_fade_tests
    SOURCES Commando/CaptureFadeTests.cpp)
target_include_directories(commando_capture_fade_tests PRIVATE "${code_dir}/Commando")

# The time and date order of the load and save game lists, header-only, portable.
w3d_add_test(commando_save_list_sort_tests
    SOURCES Commando/SaveListSortTests.cpp)
target_include_directories(commando_save_list_sort_tests PRIVATE "${code_dir}/Commando")
target_compile_features(commando_save_list_sort_tests PRIVATE cxx_std_20)

# What an enhancement checkbox of the options shows when they open and what closing them writes, header-only, portable.
w3d_add_test(commando_enhancement_check_tests
    SOURCES Commando/EnhancementCheckTests.cpp)
target_include_directories(commando_enhancement_check_tests PRIVATE "${code_dir}/Commando")

# Initial data safe keys, different every run (they were constant: aaaaaaaa / 55555555), portable.
w3d_add_test(commando_datasafe_keys_tests
    SOURCES Commando/DataSafeKeysTests.cpp)
target_include_directories(commando_datasafe_keys_tests PRIVATE "${code_dir}/Commando")

w3d_add_test(ww3d2_materials_tests
    SOURCES ww3d2/MaterialsTests.cpp)
target_include_directories(ww3d2_materials_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_mesh_vertex_normals_tests
    SOURCES ww3d2/MeshVertexNormalsTests.cpp)
target_include_directories(ww3d2_mesh_vertex_normals_tests PRIVATE "${code_dir}/ww3d2")

w3d_add_test(ww3d2_detail_tests
    SOURCES ww3d2/DetailTests.cpp)
target_include_directories(ww3d2_detail_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_water_raster_tests
    SOURCES ww3d2/WaterRasterTests.cpp)
target_include_directories(ww3d2_water_raster_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_shore_wet_tests
    SOURCES ww3d2/ShoreWetTests.cpp)
target_include_directories(ww3d2_shore_wet_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

w3d_add_test(ww3d2_png_decode_tests
    SOURCES ww3d2/PngDecodeTests.cpp)
target_include_directories(ww3d2_png_decode_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Explosion light scale of Code/Combat/transientlights.cpp (portable header).
w3d_add_test(combat_transient_lights_scale_tests
    SOURCES Combat/TransientLightsScaleTests.cpp)
target_include_directories(combat_transient_lights_scale_tests PRIVATE "${code_dir}/Combat")

# Headlight lamp moved out of its own vehicle, Code/Combat/vehicle.cpp (portable header).
w3d_add_test(combat_headlight_place_tests
    SOURCES Combat/HeadlightPlaceTests.cpp)
target_include_directories(combat_headlight_place_tests PRIVATE "${code_dir}/Combat")

# Lights of aircraft from their light sprites, Code/Combat/transientlights.cpp (portable header).
w3d_add_test(combat_aircraft_lamp_tests
    SOURCES Combat/AircraftLampTests.cpp)
target_include_directories(combat_aircraft_lamp_tests PRIVATE "${code_dir}/Combat")

# Off-screen units whose ray traced shadow reaches the view, Code/Combat/combat.cpp (portable header).
w3d_add_test(combat_unit_shadow_reach_tests
    SOURCES Combat/UnitShadowReachTests.cpp)
target_include_directories(combat_unit_shadow_reach_tests PRIVATE "${code_dir}/Combat")

# Debris chunk counts of Code/Combat/debrismgr.cpp (portable header).
w3d_add_test(combat_debris_rules_tests
    SOURCES Combat/DebrisRulesTests.cpp)
target_include_directories(combat_debris_rules_tests PRIVATE "${code_dir}/Combat")

# Lingering smoke column of heavy explosions, Code/Combat/blasteffects.cpp (portable header).
w3d_add_test(combat_smoke_column_tests
    SOURCES Combat/SmokeColumnTests.cpp)
target_include_directories(combat_smoke_column_tests PRIVATE "${code_dir}/Combat")

# Level name for the renderer's per-level settings, Code/Combat/combat.cpp (portable header).
w3d_add_test(combat_level_render_name_tests
    SOURCES Combat/LevelRenderNameTests.cpp)
target_include_directories(combat_level_render_name_tests PRIVATE "${code_dir}/Combat")

w3d_add_test(ww3d2_sorting_run_tests
    SOURCES ww3d2/SortingRunTests.cpp)
target_include_directories(ww3d2_sorting_run_tests PRIVATE "${code_dir}/ww3d2")

# Global ambient saved with each sorted draw (sortingambient.h, portable).
w3d_add_test(ww3d2_sorting_ambient_tests
    SOURCES ww3d2/SortingAmbientTests.cpp)
target_include_directories(ww3d2_sorting_ambient_tests PRIVATE "${code_dir}/ww3d2")

# Smooth vehicle meshes: meshes.json index and lookup (hdmesh_index.h, portable).
w3d_add_test(ww3d2_hd_mesh_tests
    SOURCES ww3d2/HDMeshTests.cpp)
target_include_directories(ww3d2_hd_mesh_tests PRIVATE "${code_dir}/ww3d2")

# HD HUD pictures: the HdHud switch and the world / HUD folder pick (hdtexture_hud.h, portable).
w3d_add_test(ww3d2_hd_hud_tests
    SOURCES ww3d2/HDHudTests.cpp)
target_include_directories(ww3d2_hd_hud_tests PRIVATE "${code_dir}/ww3d2")

# BC7 HD textures: DDS header parser (DX9 FourCC and DX10) and the BC7 block decoder, checked against Pillow (portable headers).
w3d_add_test(ww3d2_dds_bc7_tests
    SOURCES ww3d2/DdsBc7Tests.cpp)
target_include_directories(ww3d2_dds_bc7_tests PRIVATE "${code_dir}/ww3d2")

# Generated normal maps: one line of Data\HD\normals\normals.txt (hdnormal_line.h; header only, portable).
w3d_add_test(ww3d2_hd_normal_line_tests
    SOURCES ww3d2/HdNormalLineTests.cpp)
target_include_directories(ww3d2_hd_normal_line_tests PRIVATE "${code_dir}/ww3d2")

# Parallax occlusion mapping: fade, steps, the march and the self-shadow (vk_parallax.h; header only, portable).
w3d_add_test(ww3d2_parallax_tests
    SOURCES ww3d2/ParallaxTests.cpp)
target_include_directories(ww3d2_parallax_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")

# Surface wear: grime relative to the local mean, albedo and the strength setting (vk_wear.h; header only, portable).
w3d_add_test(ww3d2_wear_tests
    SOURCES ww3d2/WearTests.cpp)
target_include_directories(ww3d2_wear_tests PRIVATE "${code_dir}/ww3d2/rhi/vulkan")
