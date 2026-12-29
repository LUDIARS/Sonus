snd_add_test(music_test
  SOURCES music_smoke_test.cpp music_timeline_test.cpp
  LINK sonus_music sonus_mocks)
# Unit tests reach the module's private headers (time line math).
target_include_directories(music_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

# Score music (design.md 8.8): MIDI, score data, the player; one test plays through `sonus`.
snd_add_test(music_score_test
  SOURCES music_score_test.cpp
  LINK sonus_music sonus sonus_mocks)
target_include_directories(music_score_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
set_tests_properties(music_score_test PROPERTIES TIMEOUT 600)
