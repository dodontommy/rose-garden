# whole-game-bot: plays a credit of a game to its ending and writes the whole game's list (README.md).
add_executable(whole-game-bot bot.cpp)
target_link_libraries(whole-game-bot PRIVATE ibara-machine ibara-recomp)
if(MSVC)
  target_compile_options(whole-game-bot PRIVATE /W4 /utf-8 /fp:precise)
else()
  target_compile_options(whole-game-bot PRIVATE -Wall -Wextra -ffp-contract=off)
endif()
