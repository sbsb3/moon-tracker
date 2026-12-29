add_library(tracker_engine STATIC
    engine.cpp
    engine.h
    graph.cpp
    graph.h
    live_patterns.cpp
    live_patterns.h
    metamodule.cpp
    metamodule.h
    metronome.cpp
    metronome.h
    midi_message.h
    midi_player.cpp
    midi_player.h
    midi_sender.cpp
    midi_sender.h
    midi_sync.cpp
    midi_sync.h
    module_factory.cpp
    module_factory.h
    module_midi.cpp
    module_midi.h
    performance.h
    player.cpp
    player.h
    sequencer.cpp
    sequencer.h
    signals.cpp
    signals.h
    sound_recorder.cpp
    sound_recorder.h
    spsc_queue.h)
target_include_directories(tracker_engine PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tracker_engine PUBLIC tracker_core tracker_modules PRIVATE tracker_formats tracker_options)
