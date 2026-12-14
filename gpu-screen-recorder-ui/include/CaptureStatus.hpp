#pragma once

#include <stdint.h>

namespace gsr {
    enum class RecordingStatus {
        NONE,
        REPLAY,
        RECORD,
        STREAM
    };

    struct CaptureStatus {
        RecordingStatus recording_status = RecordingStatus::NONE;
        bool paused = false;
        bool stopping = false;
        bool recording_in_session = false;
        int replay_time_seconds = 0;
        int64_t replay_buffer_seconds = 0;
        int64_t recording_seconds = 0;
        int64_t streaming_seconds = 0;

        bool is_replay_active() const;
        bool is_recording_active() const;
        bool is_recording_paused() const;
        bool is_streaming_active() const;
        bool is_stopping(RecordingStatus status) const;

        bool operator==(const CaptureStatus &other) const;
        bool operator!=(const CaptureStatus &other) const;
    };
}
