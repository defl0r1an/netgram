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


def test_story_streaming_is_seekable_and_has_controls():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    restart = function_body(
        source,
        "void OverlayWidget::restartAtSeekPosition(\n\t\tcrl::time position")
    create = function_body(
        source,
        "bool OverlayWidget::createStreamingObjects()")

    start = function_body(
        source,
        "void OverlayWidget::startStreamingAt(\n"
        "\t\tcrl::time position,\n"
        "\t\tStreaming::FrameSeek frameSeek,\n"
        "\t\tstd::optional<int64> videoSeekPts,")
    controls = function_body(source, "bool OverlayWidget::streamingRequiresControls()")
    update = function_body(source, "void OverlayWidget::updatePlaybackState()")
    controller = read("SourceFiles/media/stories/media_stories_controller.cpp")
    assert "startStreamingAt(" in restart
    assert ".seekable = true" in start
    assert ".seekable = !_stories" not in start
    assert "_streamed->instance.play(options)" in start
    # Stories use their own slider and must receive state without the
    # desktop playback bar, including silent video.
    assert "if (streamingRequiresControls())" in create
    assert "std::make_unique<PlaybackControls>(" in create
    assert "return !_stories" in controls
    assert "!_streamed->controls && !_stories" in update
    assert "_stories->updatePlayback(state)" in update
    assert "_slider->updatePlayback(state)" in controller


def test_story_slider_exposes_seek_callbacks():
    delegate = read("SourceFiles/media/stories/media_stories_delegate.h")
    controller_h = read("SourceFiles/media/stories/media_stories_controller.h")
    controller_cpp = read("SourceFiles/media/stories/media_stories_controller.cpp")
    slider_h = read("SourceFiles/media/stories/media_stories_slider.h")
    slider_cpp = read("SourceFiles/media/stories/media_stories_slider.cpp")

    assert "virtual void storiesSeekProgress(float64 progress) = 0;" in delegate
    assert "virtual void storiesSeekFinished(float64 progress) = 0;" in delegate
    assert "void sliderSeekProgress(float64 progress);" in controller_h
    assert "void sliderSeekFinished(float64 progress);" in controller_h
    assert "Controller::sliderSeekProgress(float64 progress)" in controller_cpp
    assert "Controller::sliderSeekFinished(float64 progress)" in controller_cpp
    assert "handleSeekProgress(QPoint position)" in slider_h
    assert "handleSeekFinished(QPoint position)" in slider_h
    press = function_body(slider_cpp, "void mousePressEvent(")
    drag = function_body(slider_cpp, "void mouseMoveEvent(")
    release = function_body(slider_cpp, "void mouseReleaseEvent(")
    assert "Qt::LeftButton && _slider->seekAvailable()" in press
    assert "_slider->handleSeekStart(e->pos())" in press
    assert "_slider->_seeking" in drag
    assert "_slider->handleSeekProgress(e->pos())" in drag
    assert "Qt::LeftButton && _slider->_seeking" in release
    assert "_slider->handleSeekFinished(e->pos())" in release
    assert "!_data.videoStream && _controller->sliderSeekAvailable()" in (
        function_body(slider_cpp, "bool Slider::seekAvailable() const"))
    assert "!_photoPlayback && !videoStream()" in (
        function_body(controller_cpp, "bool Controller::sliderSeekAvailable() const"))
    start = function_body(slider_cpp, "void Slider::handleSeekStart(")
    assert "_seeking = true" in start and "handleSeekProgress(position)" in start
    for event in ("Progress", "Finished"):
        handler = function_body(slider_cpp, f"void Slider::handleSeek{event}(")
        callback = function_body(controller_cpp, f"void Controller::sliderSeek{event}(")
        assert f"_controller->sliderSeek{event}(*progress)" in handler
        assert f"_delegate->storiesSeek{event}(progress)" in callback
    assert "_seeking = false" in function_body(slider_cpp, "void Slider::handleSeekFinished(")


def test_story_slider_uses_the_same_buffered_seek_as_video():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    progress = function_body(source, "void OverlayWidget::storiesSeekProgress(")
    finish = function_body(source, "void OverlayWidget::storiesSeekFinished(")
    position = function_body(source, "OverlayWidget::seekPositionForProgress(")
    seek = function_body(source, "void OverlayWidget::playbackControlsSeekFinished(")

    assert "!_streamed->instance.player().paused()" in progress
    assert "_streamed->pausedBySeek = true" in progress
    assert "_streamed->instance.pause()" in progress
    assert "seekPositionForProgress(progress)" in finish
    assert "duration <= 0 || duration == kDurationUnavailable" in position
    assert "std::clamp(progress, 0., 1.)" in position
    assert "playbackControlsSeekFinished(*position)" in finish
    assert "_streamingStartPaused = !_streamed->pausedBySeek" in seek
    assert "seekFramePolicyForPosition(" in seek
    assert "Streaming::SeekFramePolicy::Nearest" in seek
    assert "restartFailedStreamingAt(position)" in seek


def test_story_content_click_toggles_pause_on_release():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    release = function_body(source, "void OverlayWidget::handleMouseRelease(")

    assert "_storyContentPressTogglesPause" in source
    assert "_stories->togglePaused(!_stories->paused())" in release
    assert "_stories->contentPressed(false)" not in release


def test_overlay_key_press_keeps_ctrl_modifier_available():
    source = read("SourceFiles/media/view/media_view_overlay_widget.cpp")
    key_press = function_body(source, "void OverlayWidget::handleKeyPress(")

    assert "const auto modifiers = e->modifiers();" in key_press
    assert "const auto ctrl = modifiers.testFlag(Qt::ControlModifier);" in key_press
    assert "key == Qt::Key_C && ctrl" in key_press
    assert "} else if (ctrl) {" in key_press


def test_video_message_content_click_opens_media_viewer():
    source = read("SourceFiles/history/view/media/history_view_gif.cpp")
    text_state = function_body(source, "TextState Gif::textState(")
    play_animation = function_body(source, "void Gif::playAnimation(bool autoplay)")
    pressed = function_body(
        source,
        "void Gif::clickHandlerPressedChanged(")

    assert "::Media::View::ResolveOpenRoute(_data)" in text_state
    assert "::Media::View::OpenRoute::MediaView" in text_state
    assert "::Media::View::ResolveOpenRoute(_data)" in play_animation
    assert "::Media::View::OpenRoute::MediaView" in play_animation
    assert "result.link = _openl;" in text_state
    route = text_state[text_state.index("::Media::View::ResolveOpenRoute(_data)"):]
    assert route.index("result.link = _openl;") < route.index("result.link = _seekl;")
    # A click on a separate seek handle may still toggle playback. The
    # viewer link itself must never fall back to the voice player.
    handle = function_body(pressed, "if (_seekl && handler == _seekl)")
    assert "playPauseCancelClicked" not in pressed.replace(handle, "")
    assert "AudioMsgId::Type::Voice" in handle
    assert "finishSeeking(" in handle

    links = read("SourceFiles/history/view/media/history_view_file.cpp")
    open_link = function_body(links, "const auto makeOpenLink =")
    assert "if (!openHook || !openHook())" in open_link
    assert "elementOpenDocument(document, id)" in open_link
    hook = function_body(source, "setDocumentLinks(_data, realParent, [=]")
    ordinary = function_body(hook, "if (_data->isVideoMessage())")
    assert "_data->createMediaView()->canBePlayed()" in hook
    assert "attached->document() != _data.get()" in ordinary
    assert "attached->ttlSeconds()" in ordinary
    assert "_realParent->isE2ECloudDecrypted()" in ordinary
    assert "!_realParent->allowsMediaDownloadControls()" in ordinary
    assert "_data->forbidsFileSave()" in ordinary
    assert ordinary.index("return false;") < ordinary.index("InterceptClientEvent(")
    assert 'u"play_message"_q' in ordinary
    assert ordinary.index("InterceptClientEvent(") < ordinary.index("return true;")
    assert "playAnimation(false); return true;" in " ".join(hook.split())
    assert "playPause" not in hook

    animation = " ".join(play_animation.split())
    viewer = animation[:animation.index("} else if")]
    assert "OpenRoute::MediaView && !autoplay" in viewer
    assert "elementOpenDocument( _data, _parent->data()->fullId(), true)" in viewer
    assert "playPause" not in viewer
    inner = read("SourceFiles/history/history_inner_widget.cpp")
    delegate = function_body(inner, "void HistoryInner::elementOpenDocument(")
    assert "openDocument( document, showInMediaView," in " ".join(delegate.split())
    session = read("SourceFiles/window/window_session_controller.cpp")
    dispatch = function_body(session, "void SessionController::openDocument(")
    explicit = function_body(dispatch, "else if (showInMediaView)")
    assert "_window->openInMediaView(OpenRequest(" in explicit
    assert "HasSavingRestriction(item)" in explicit
    assert "ResolveDocument(" not in explicit
    assert "playPause" not in explicit
    assert dispatch.index("_window->openInMediaView(") < dispatch.index(
        "Data::ResolveDocument(")


def test_ttl_and_voice_playback_keep_the_document_resolver():
    source = read("SourceFiles/history/view/media/history_view_gif.cpp")
    resolver = read("SourceFiles/data/data_document_resolver.cpp")
    ttl = function_body(
        source, "if (_data->isVideoMessage() && media && media->ttlSeconds())")
    assert "setDocumentLinks(_data, realParent);" in ttl
    assert "playAnimation(" not in ttl
    playable = function_body(resolver, "else if (media->canBePlayed())")
    assert "document->isVoiceMessage()" in playable
    assert "document->isVideoMessage()" in playable
    assert playable.index("InterceptClientEvent(") < playable.index("->playPause(")
    assert "item->media()->ttlSeconds()" in playable
    assert "ShowTTLMediaLayerWidget(controller, item)" in playable


def main() -> None:
    test_story_streaming_is_seekable_and_has_controls()
    test_story_slider_exposes_seek_callbacks()
    test_story_slider_uses_the_same_buffered_seek_as_video()
    test_story_content_click_toggles_pause_on_release()
    test_overlay_key_press_keeps_ctrl_modifier_available()
    test_video_message_content_click_opens_media_viewer()
    test_ttl_and_voice_playback_keep_the_document_resolver()


if __name__ == "__main__":
    main()
