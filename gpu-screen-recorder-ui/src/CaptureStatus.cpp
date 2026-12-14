#include "../include/CaptureStatus.hpp"

namespace gsr {
    bool CaptureStatus::is_replay_active() const {
        return recording_status == RecordingStatus::REPLAY;
    }

    bool CaptureStatus::is_recording_active() const {
        return recording_status == RecordingStatus::RECORD || recording_in_session;
    }

    bool CaptureStatus::is_recording_paused() const {
        return recording_status == RecordingStatus::RECORD && paused;
    }

    bool CaptureStatus::is_streaming_active() const {
        return recording_status == RecordingStatus::STREAM;
    }

    bool CaptureStatus::is_stopping(RecordingStatus status) const {
        return stopping && recording_status == status;
    }

    bool CaptureStatus::operator==(const CaptureStatus &other) const {
        return recording_status == other.recording_status
            && paused == other.paused
            && stopping == other.stopping
            && recording_in_session == other.recording_in_session
            && replay_time_seconds == other.replay_time_seconds
            && replay_buffer_seconds == other.replay_buffer_seconds
            && recording_seconds == other.recording_seconds
            && streaming_seconds == other.streaming_seconds;
    }

    bool CaptureStatus::operator!=(const CaptureStatus &other) const {
        return !operator==(other);
    }
}
