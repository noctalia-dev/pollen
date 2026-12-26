"""Use the public desktop portal as an ordinary application in the session VM."""

import os
import subprocess
import sys
from pathlib import Path

from gi.repository import Gio, GLib

SERVICE = "org.freedesktop.portal.Desktop"
DESKTOP = "/org/freedesktop/portal/desktop"
PREFIX = "org.freedesktop.portal."
bus = Gio.bus_get_sync(Gio.BusType.SESSION)


def request(interface, method, parameters, *, expected=0):
    loop = GLib.MainLoop()
    replies = []

    def response(connection, sender, path, iface, signal, data):
        if path == handle:
            replies.append(data.unpack())
            loop.quit()

    # Subscribe before calling. Responses can arrive before the method returns.
    subscription = bus.signal_subscribe(
        SERVICE,
        PREFIX + "Request",
        "Response",
        None,
        None,
        Gio.DBusSignalFlags.NONE,
        response,
    )
    try:
        (handle,) = bus.call_sync(
            SERVICE,
            DESKTOP,
            PREFIX + interface,
            method,
            parameters,
            None,
            Gio.DBusCallFlags.NONE,
            30000,
        ).unpack()
        timeout = GLib.timeout_add_seconds(60, loop.quit)
        loop.run()
        if not replies:
            raise TimeoutError(method)
        GLib.source_remove(timeout)
        status, result = replies[0]
        if status != expected:
            raise RuntimeError(f"{method} returned {status}")
        return result
    finally:
        bus.signal_unsubscribe(subscription)


def file_picker(save=False):
    folder = Path.home() / "Pictures"
    folder.mkdir(exist_ok=True)
    options = {"current_folder": GLib.Variant("ay", os.fsencode(folder) + b"\0")}
    if save:
        target = folder / "Saved.txt"
        method, title = "SaveFile", "Save a file"
        options["current_name"] = GLib.Variant("s", target.name)
    else:
        target = folder / "Sample.txt"
        method, title = "OpenFile", "Open a file"
        target.write_text("Pollen")
    reply = request(
        "FileChooser", method, GLib.Variant("(ssa{sv})", ("", title, options))
    )
    assert reply["uris"] == [target.as_uri()], reply


def screenshot(cancel=False):
    options = {"interactive": GLib.Variant("b", True)}
    reply = request(
        "Screenshot",
        "Screenshot",
        GLib.Variant("(sa{sv})", ("", options)),
        expected=1 if cancel else 0,
    )
    if cancel:
        assert "uri" not in reply, reply
        return
    image = Path(Gio.File.new_for_uri(reply["uri"]).get_path()).read_bytes()
    assert image.startswith(b"\x89PNG\r\n\x1a\n") and image[-8:-4] == b"IEND"
    (Path.home() / "capture.png").write_bytes(image)


def screencast():
    options = {"session_handle_token": GLib.Variant("s", "pollen_test")}
    reply = request("ScreenCast", "CreateSession", GLib.Variant("(a{sv})", (options,)))
    session = reply["session_handle"]
    try:
        options = {"types": GLib.Variant("u", 1)}
        request(
            "ScreenCast", "SelectSources", GLib.Variant("(oa{sv})", (session, options))
        )
        reply = request(
            "ScreenCast", "Start", GLib.Variant("(osa{sv})", (session, "", {}))
        )
        node, properties = reply["streams"][0]
        result, fds = bus.call_with_unix_fd_list_sync(
            SERVICE,
            DESKTOP,
            PREFIX + "ScreenCast",
            "OpenPipeWireRemote",
            GLib.Variant("(oa{sv})", (session, {})),
            None,
            Gio.DBusCallFlags.NONE,
            10000,
            None,
        )
        fd = fds.get(result.unpack()[0])
        try:
            # A node ID alone does not establish that the app can consume the stream.
            frame = subprocess.run(
                [
                    "gst-launch-1.0",
                    "-q",
                    "pipewiresrc",
                    f"fd={fd}",
                    f"path={node}",
                    "num-buffers=1",
                    "!",
                    "video/x-raw",
                    "!",
                    "fdsink",
                    "fd=1",
                ],
                pass_fds=(fd,),
                stdout=subprocess.PIPE,
                check=True,
                timeout=20,
            )
            width, height = properties["size"]
            assert len(frame.stdout) >= width * height > 0, "incomplete PipeWire frame"
            print(f"Received {len(frame.stdout)} bytes from node {node}")
        finally:
            os.close(fd)
    finally:
        bus.call_sync(
            SERVICE,
            session,
            PREFIX + "Session",
            "Close",
            None,
            None,
            Gio.DBusCallFlags.NONE,
            10000,
        )


if __name__ == "__main__":
    assert os.environ["XDG_CURRENT_DESKTOP"] == "pollen:umbriel"
    {
        "open": file_picker,
        "save": lambda: file_picker(save=True),
        "cancel": lambda: screenshot(cancel=True),
        "screenshot": screenshot,
        "screencast": screencast,
    }[sys.argv[1]]()
    print("success")
