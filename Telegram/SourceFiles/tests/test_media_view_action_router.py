from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


def read(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 0
    for index in range(brace, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[brace + 1:index]
    raise AssertionError(f"body not found for {signature}")


def test_action_router_api_exists():
    header = read("SourceFiles/media/view/media_view_action_router.h")
    source = read("SourceFiles/media/view/media_view_action_router.cpp")

    assert "enum class Action" in header
    assert "StepFrame" in header
    assert "struct ActionContext" in header
    assert "struct ActionRequest" in header
    assert "struct ActionHandlers" in header
    assert "ResolveAction(" in header
    assert "ExecuteAction(" in header
    assert "ActionContext context" in header
    assert "enum class OpenRoute" in header
    assert "ResolveOpenRoute(" in header
    assert "ResolveAction(ActionContext context)" in source
    assert "ExecuteAction(" in source
    assert "ResolveOpenRoute(" in source
    assert "OpenRoute::MediaView" in source


def test_action_router_is_registered_in_build_list():
    source = read("CMakeLists.txt")

    assert "media/view/media_view_action_router.cpp" in source
    assert "media/view/media_view_action_router.h" in source


def test_ctrl_arrow_resolves_to_frame_step():
    source = read("SourceFiles/media/view/media_view_action_router.cpp")

    assert "Qt::Key_Left" in source
    assert "Qt::Key_Right" in source
    assert "Qt::ControlModifier" in source
    assert "Action::StepFrame" in source
    assert "direction = -1" in source
    assert "direction = 1" in source


def test_router_owns_chapter_and_legacy_frame_step_keys():
    header = read("SourceFiles/media/view/media_view_action_router.h")
    source = read("SourceFiles/media/view/media_view_action_router.cpp")
    overlay = read("SourceFiles/media/view/media_view_overlay_widget.cpp")

    assert "JumpChapter" in header
    assert "Action::JumpChapter" in source
    assert "context.hasTimestamps" in source
    assert "Qt::AltModifier" in source
    assert "Qt::Key_Period" in source
    assert "Qt::Key_Comma" in source
    assert "context.paused" in source
    assert "nextTimestamp" in overlay
    assert "prevTimestamp" in overlay
    assert "showChapterIndicator" in overlay


def test_overlay_delegates_media_keys_before_story_fallback():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    body = function_body(
        source,
        "void OverlayWidget::handleKeyPress(not_null<QKeyEvent*> e)")

    assert "Media::View::ResolveAction" in body
    assert "executeMediaViewAction" in body
    assert body.index("Media::View::ResolveAction") < body.index(
        "_stories->tryProcessKeyInput(e)")
    router = read("SourceFiles/media/view/media_view_action_router.cpp")

    assert "Action::StepFrame" in router
    assert "flushPendingFrameStep()" in source


def test_overlay_handle_keypress_no_longer_duplicates_router_actions():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    body = function_body(
        source,
        "void OverlayWidget::handleKeyPress(not_null<QKeyEvent*> e)")

    assert "const auto toggleFull" not in body
    assert "key == Qt::Key_K" not in body
    assert "key == Qt::Key_J" not in body
    assert "key == Qt::Key_L)" not in body
    assert "key == Qt::Key_Period" not in body
    assert "key == Qt::Key_Comma" not in body
    assert "restartAtProgress(index / 10.0)" not in body
    assert "seekRelativeTime(" not in body


def test_story_media_actions_keep_story_pause_state():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    body = function_body(
        source,
        "bool OverlayWidget::executeMediaViewAction(")

    assert "Media::View::ExecuteAction" in body
    assert "switch (request.action)" not in body
    assert "_stories->togglePaused(!_stories->paused())" in body
    assert "_stories->togglePaused(true)" in body


def test_frame_step_uses_decoded_frame_seek_policy():
    common = read("SourceFiles/media/streaming/media_streaming_common.h")
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    body = function_body(source, "void OverlayWidget::flushPendingFrameStep()")

    assert "enum class SeekFramePolicy" in common
    assert "AtOrAfter" in common
    assert "AtOrBefore" in common
    assert "Nearest" in common
    assert "enum class FrameSeek" in common
    assert "Streaming::FrameSeek::Forward" in body
    assert "Streaming::FrameSeek::Backward" in body
    assert "player.frameStepAnchor(frameSeek)" in body
    assert "player.videoPosition()" in body
    assert "!anchor" in body
    assert "startStreamingAt(position, frameSeek, anchor)" in body
    assert "fps" not in body.lower()
    assert "kFrameStepFallbackFps" not in source
    assert "seekRelativeTime(" not in body
    assert "seekFrameByApproximatePosition" not in source

    start = function_body(
        source,
        "void OverlayWidget::startStreamingAt(\n"
        "\t\tcrl::time position,\n"
        "\t\tStreaming::FrameSeek frameSeek,\n"
        "\t\tstd::optional<int64> videoSeekPts,")
    assert ".frameSeek = frameSeek" in start
    assert ".videoSeekPts = videoSeekPts" in start
    assert ".seekable = true" in start
    assert ".seekFramePolicy = policy" in start
    assert "frameSeek != Streaming::FrameSeek::None" in start
    assert start.index("instance.play(options)") < start.index("instance.pause()")


def test_slider_seek_finished_snaps_to_nearest_decoded_frame():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    body = function_body(
        source,
        "void OverlayWidget::playbackControlsSeekFinished(crl::time position)")

    assert "Streaming::Error::LoadFailed" in body
    assert "restartFailedStreamingAt(position)" in body
    assert "_streamingStartPaused = !_streamed->pausedBySeek" in body
    assert "SeekFramePolicy::Nearest" in body
    assert "restartAtSeekPosition(" in body
    assert "seekFramePolicyForPosition(" in body
    assert body.index("restartFailedStreamingAt(position)") < body.index(
        "restartAtSeekPosition(")


def test_streaming_initial_seek_can_choose_previous_or_nearest_frame():
    common = read("SourceFiles/media/streaming/media_streaming_common.h")
    source = read("SourceFiles/media/streaming/media_streaming_video_track.cpp")

    assert "SeekFramePolicy seekFramePolicy" in common
    assert "selectInitialSeekFrame" in source
    assert "SeekFramePolicy::AtOrBefore" in source
    assert "SeekFramePolicy::Nearest" in source
    assert "_initialSkippingFrame" in source


def test_exact_frame_seek_is_buffer_gated():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    header = read("SourceFiles/media/view/media_view_overlay_widget.h")
    exact_ready = function_body(
        source,
        "bool OverlayWidget::exactFrameSeekReady(crl::time position) const")
    gate = function_body(source, "constexpr bool CanSnapToNearestFrame(")
    policy = function_body(source, "OverlayWidget::seekFramePolicyForPosition(")
    player = read("SourceFiles/media/streaming/media_streaming_player.cpp")
    local = function_body(player, "bool Player::localOrCached() const")
    legacy = function_body(player, "Player::prepareLegacyState() const")

    assert "exactFrameSeekReady(crl::time position) const" in header
    assert "seekFramePolicyForPosition" in header
    assert "!_remoteLoader || _fullInCacheSinceStart.value_or(false)" in local
    assert "receivedTill = localOrCached() ? 0 : getCurrentReceivedTill(" in (
        " ".join(legacy.split()))
    assert "player.localOrCached()" in exact_ready
    assert "state.receivedTill <= 0" in exact_ready
    assert "_chosenQuality == _document" in exact_ready
    assert "&& _documentMedia->loaded()" in exact_ready
    assert "!_documentMedia->loaded()" not in exact_ready
    assert "CanSnapToNearestFrame(" in exact_ready
    assert "receivedTill >= length" in gate
    assert "position <= receivedTill - kExactFrameSeekLoadAhead" in gate
    assert "exactFrameSeekReady(position)" in policy
    assert "? policy : Streaming::SeekFramePolicy::AtOrAfter" in (
        " ".join(policy.split()))


def test_frame_step_shows_every_real_frame():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    header = read("SourceFiles/media/view/media_view_overlay_widget.h")
    player = read("SourceFiles/media/streaming/media_streaming_player.cpp")
    file = read("SourceFiles/media/streaming/media_streaming_file.cpp")
    video = read("SourceFiles/media/streaming/media_streaming_video_track.cpp")
    anchor = function_body(player, "Player::frameStepAnchor(FrameSeek direction)")
    play = function_body(player, "void Player::play(")
    resume = function_body(player, "void Player::resume()")
    seek = function_body(file, "void File::Context::seekToPosition(")
    first = function_body(video, "bool VideoTrackObject::tryReadFirstFrame(")
    reached = function_body(video, "constexpr bool SeekAnchorReached(")

    # Repeated backwards steps must be anchored to the displayed decoder
    # frame, never to the most recently appended image in a side history.
    assert "_frameStepHistory" not in header + source
    assert "frameStepBrowsingImage" not in source
    assert "_video->framePts()" in anchor
    assert "pts == kTimeUnknown" in anchor
    assert "_options.frameSeek == direction" in anchor
    assert "FrameSeek::Backward) ? (pts >= anchor) : (pts <= anchor)" in anchor
    assert "seekPts && _options.frameSeek == FrameSeek::Backward" in play
    assert play.index("--*seekPts") < play.index(".videoSeekPts = seekPts")
    assert "video.codec ? options.videoSeekPts : std::nullopt" in file
    assert "const auto pts = seekPts ? *seekPts" in " ".join(seek.split())
    assert "AVSEEK_FLAG_BACKWARD" in seek
    assert "SeekAnchorReached(" in first
    assert "FramePts(_stream)" in first
    assert "FrameSeek::Forward) ? (pts > anchor) : (pts >= anchor)" in reached
    back = first[first.index("backward && _initialSkippingFrame"):]
    assert back.index("std::swap(_initialSkippingFrame, _stream.decodedFrame)") < (
        back.index("fillStateFromFrame()")) < back.index("processFirstFrame()")
    assert "options.frameSeek = FrameSeek::None" in resume
    assert "options.videoSeekPts = _video->framePts()" in resume
    assert "play(options)" in resume


def test_frame_step_queue_waits_for_ready_and_cancels_on_restart():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    flush = function_body(source, "void OverlayWidget::flushPendingFrameStep()")
    ready = function_body(source, "void OverlayWidget::streamingReady(")
    execute = function_body(source, "bool OverlayWidget::executeMediaViewAction(")
    cancel = function_body(source, "void OverlayWidget::cancelPendingFrameSteps()")

    step = execute.split(".stepFrame =", 1)[1].split(".jumpChapter =", 1)[0]
    assert "!_stories && !_streamed->instance.player().paused()" in step
    assert "!videoShown()" in step and "_streamedQualityChangeFinished" in step
    assert step.index("!_streamed->instance.player().active()") < step.index(
        "playbackPauseResume()") < step.index("_frameStepPending = std::clamp(")
    assert "_frameStepPending = std::clamp(" in execute
    assert "-kFrameStepPendingLimit" in execute
    assert "_frameStepPending && !_frameStepThrottle.isActive()" in ready
    assert "_frameStepThrottle.callOnce(0)" in ready
    assert flush.index("!player.paused()") < flush.index("!player.ready()")
    wait = flush[flush.index("!player.ready()"):flush.index("const auto direction")]
    assert "return;" in wait and "callOnce(" not in wait
    assert "_frameStepPending -= direction" in flush
    assert "_frameStepThrottle.callOnce(kFrameStepThrottleMs)" in flush
    assert "_frameStepThrottle.cancel()" in cancel and "_frameStepPending = 0" in cancel
    for name in ("clearStreaming", "handleStreamingError", "playbackPauseResume",
                 "restartAtSeekPosition", "handleStreamingUpdate"):
        assert "cancelPendingFrameSteps()" in function_body(
            source, f"void OverlayWidget::{name}(")


def test_retained_frames_pass_the_same_size_and_position_checks():
    video = read("SourceFiles/media/streaming/media_streaming_video_track.cpp")
    read_frame = function_body(video, "auto VideoTrackObject::readFrame(")
    select = function_body(video, "bool VideoTrackObject::selectInitialSeekFrame()")
    position = function_body(video, "crl::time VideoTrackObject::currentFramePosition()")
    normalize = function_body(video, "constexpr crl::time NormalizedFramePosition(")

    assert read_frame.count("return FrameResult::Done;") == 1
    for route in ("base::take(_initialNextFrame)", "base::take(_initialSkippingFrame)",
                  "ReadNextFrame(_stream)"):
        assert read_frame.index(route) < read_frame.index("ValidFrameSize(")
    assert "kMaxFrameArea" in read_frame
    assert read_frame.index("ValidFrameSize(") < read_frame.index(
        "currentFramePosition()") < read_frame.index("frame->position = position")
    assert "if (position == kTimeUnknown)" in read_frame
    assert "NormalizedFramePosition(" in select and "NormalizedFramePosition(" in position
    assert "position == kTimeUnknown" in normalize
    assert "position == kFinishedPosition" in normalize
    assert "position > kDurationMax" in normalize
    assert "duration <= 0" in normalize
    assert "shift + std::clamp(position, crl::time(0), duration - 1)" in normalize
    assert "currentPosition == _options.position" in select
    assert "_initialNextFrame = std::move(_stream.decodedFrame)" in select
    assert "_syncTimePoint.trackTime = previousPosition" in select


def test_video_message_open_routing_uses_shared_helper():
    source = read("SourceFiles/history/view/media/history_view_gif.cpp")
    text_state = function_body(source, "TextState Gif::textState(")
    play_animation = function_body(source, "void Gif::playAnimation(bool autoplay)")

    assert "media/view/media_view_action_router.h" in source
    assert "ResolveOpenRoute(_data)" in text_state
    assert "OpenRoute::MediaView" in text_state
    assert "} else if (_data->isVideoMessage()) {\n\t\t\tresult.link = _openl;" not in text_state
    assert "ResolveOpenRoute(_data)" in play_animation
    assert "OpenRoute::MediaView" in play_animation
    assert "elementOpenDocument(" in play_animation
    assert "if (_data->isVideoMessage() && !autoplay) {\n\t\treturn;" not in play_animation


def main() -> None:
    test_action_router_api_exists()
    test_action_router_is_registered_in_build_list()
    test_ctrl_arrow_resolves_to_frame_step()
    test_router_owns_chapter_and_legacy_frame_step_keys()
    test_overlay_delegates_media_keys_before_story_fallback()
    test_overlay_handle_keypress_no_longer_duplicates_router_actions()
    test_story_media_actions_keep_story_pause_state()
    test_frame_step_uses_decoded_frame_seek_policy()
    test_slider_seek_finished_snaps_to_nearest_decoded_frame()
    test_streaming_initial_seek_can_choose_previous_or_nearest_frame()
    test_frame_step_queue_waits_for_ready_and_cancels_on_restart()
    test_retained_frames_pass_the_same_size_and_position_checks()
    test_exact_frame_seek_is_buffer_gated()
    test_frame_step_shows_every_real_frame()
    test_video_message_open_routing_uses_shared_helper()


if __name__ == "__main__":
    main()
