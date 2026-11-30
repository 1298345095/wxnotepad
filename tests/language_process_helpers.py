"""Shared packaged language settings, Restart and owned-process lifecycle."""

from contextlib import contextmanager
from pathlib import Path

from localization_package import (
    Child,
    Process,
    _retain_startup_failure,
    environment,
    menu_id,
    menus,
    settings,
    wait_child,
)
from startup_multifile_process import package_pids, stop_scene


def language_settings(config, preference, section, identity, favorites, *, extra="", gdi=False, save=False):
    text = (
        "DetectIndentation=0\nFileWatchingMode=0\n"
        f"[Styles]\nDefaultScheme={identity}\nFavoriteSchemes={favorites}\n"
        f"[{section}]\nUseGlobalTabSettings=0\nTabWidth=6\nIndentWidth=2\nTabsAsSpaces=1\n" + extra
    )
    if gdi:
        text = "RenderingTechnology=0\n" + text
    settings(config, preference, text, save=save)


class LanguageScene:
    def __init__(self, executable, root, evidence, code, suffix):
        self.executable = executable
        self.root = root
        self.evidence = evidence
        self.code = code
        self.name = f"{code}-{suffix}"
        # A later Restart can reuse a completed scene's native PID. Keep
        # each scene's observation namespace independent of those old names.
        self.children = root / f"children-{self.name}"
        self.children.mkdir()
        self.previous_pids = package_pids(executable)
        self.child = None

    @contextmanager
    def start(self, path):
        self.path = path
        self.app = Process(
            self.executable,
            self.root / f"app-{self.name}",
            environment(self.executable, self.children, self.code),
            path,
        )
        failure = None
        try:
            yield self.app
        except BaseException as error:
            failure = error
            try:
                processes = [(self.app.folder, self.app.process)]
                processes += [
                    (self.children / str(pid), Child(pid))
                    for pid in package_pids(self.executable) - self.previous_pids - {self.app.process.pid}
                ]
                _retain_startup_failure(
                    error, self.evidence / f"{self.name}-failure", processes, Path(self.app.log.name)
                )
            except Exception as capture_error:
                error.add_note(f"Scene failure capture: {capture_error!r}")
            raise
        finally:
            stop_scene(self.executable, self.previous_pids, (self.app, self.child), failure, "Scene cleanup")

    def restart(self, command, automatic, caption, before, original, fields=()):
        previous = {folder.name for folder in self.children.iterdir()}
        self.app.begin("menu", str(command))
        assert self.app.process.wait(timeout=10) == 0
        self.child = wait_child(self.children, previous)
        for field in (
            "document_path",
            "length",
            "encoding",
            "bom",
            "eol_mode",
            "tab_width",
            "indent_width",
            *fields,
        ):
            assert self.child.state[field] == before[field], (field, before, self.child.state)
        assert self.child.process.pid != self.app.process.pid
        assert menus(self.child.state)[menu_id(self.child.state, caption)]["checked"] == "1", self.child.state
        assert caption in self.child.state["document_status"], self.child.state
        self.child.send("save")
        assert self.path.read_bytes() == original
        self.child.choose(automatic)
        assert menus(self.child.state)[automatic]["checked"] == "1"
        self.child.close()
        self.child = None

    @contextmanager
    def reopen(self, caption, lexer, comment_style):
        reopened = Process(
            self.executable,
            self.root / f"reopen-{self.name}",
            environment(self.executable, self.children, self.code),
            self.path,
        )
        try:
            assert caption in reopened.state["document_status"], reopened.state
            assert reopened.state["lexer"] == lexer, reopened.state
            assert reopened.state["style_at_caret"] == comment_style, reopened.state
            assert reopened.state["can_undo"] == "0" and reopened.state["can_redo"] == "0", reopened.state
            yield reopened
            reopened.close()
        finally:
            reopened.stop()

    def fallback(self, caption, original):
        # Unknown-file fallback exercises each stored original identity independently.
        unknown = self.root / "unknown.extension"
        unknown.write_bytes(original)
        fallback = Process(
            self.executable,
            self.root / f"default-{self.name}",
            environment(self.executable, self.children, self.code),
            unknown,
        )
        try:
            assert caption in fallback.state["document_status"], fallback.state
            fallback.close()
        finally:
            fallback.stop()
        return fallback.state

    def content_detection_fallback(self, caption, original, content_lexer):
        # Keep the original comment input and check its original content detection.
        unknown = self.root / "unknown.extension"
        unknown.write_bytes(original)
        fallback = Process(
            self.executable,
            self.root / f"default-{self.name}",
            environment(self.executable, self.children, self.code),
            unknown,
        )
        try:
            assert fallback.state["lexer"] == content_lexer, fallback.state
            content_detection = dict(fallback.state)
            assert unknown.read_bytes() == original
            # The configured default applies only when all detection stages miss.
            neutral = self.root / "neutral.extension"
            neutral.write_bytes("unclassified 界\r\n".encode("utf-8-sig"))
            fallback.send("open", str(neutral))
            assert caption in fallback.state["document_status"], fallback.state
            fallback.close()
        finally:
            fallback.stop()
        return content_detection, fallback.state
