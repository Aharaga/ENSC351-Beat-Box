cmake_minimum_required(VERSION 3.10)
project(hal C)

add_library(hal STATIC
    src/button.c
    src/rotary.c
    src/oled.c
    src/display.c
    src/fader.c
    src/audio.c
)

target_include_directories(hal SYSTEM PUBLIC 
    include
    /home/djm21/ensc351/public/myApps/arm64-libs/include
)

target_link_directories(hal PUBLIC /home/djm21/ensc351/public/myApps/arm64-libs)
target_link_libraries(hal PUBLIC gpiod asound pthread)