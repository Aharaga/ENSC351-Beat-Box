include_directories(include)
include_directories(../hal/include)

file(GLOB MY_SOURCES "src/*.c")
add_executable(PARTY_TIME ${MY_SOURCES})

# Point to your cross-compiled ARM64 libraries (gpiod, asound, etc.)
target_link_directories(PARTY_TIME PRIVATE /home/djm21/ensc351/public/myApps/arm64-libs)

# Link HAL, pthreads, and ALSA (asound)
target_link_libraries(PARTY_TIME PRIVATE hal pthread asound)

# Copy executable and audio tracks to NFS directory
add_custom_command(TARGET PARTY_TIME POST_BUILD 
  COMMAND "${CMAKE_COMMAND}" -E copy 
     "$<TARGET_FILE:PARTY_TIME>"
     "/home/djm21/ensc351/public/myApps/PARTY_TIME"
  COMMAND "${CMAKE_COMMAND}" -E copy_directory
     "${CMAKE_SOURCE_DIR}/tracks"
     "/home/djm21/ensc351/public/myApps/tracks"
  COMMENT "Copying ARM executable and audio tracks to public NFS directory")