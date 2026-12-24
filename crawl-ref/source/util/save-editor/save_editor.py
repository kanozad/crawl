#!/usr/bin/env python3
"""A local web page for editing Crawl saved characters.

All reading and writing of saves is done by `crawl --edit-character`; this only
serves the page and passes JSON between it and the game binary.
"""

import argparse
import http.server
import json
import pathlib
import secrets
import subprocess
import sys
import tempfile
import webbrowser

HERE = pathlib.Path(__file__).resolve().parent
SOURCE = HERE.parent.parent


class CrawlError(Exception):
    pass


class Crawl:
    def __init__(self, binary, directory, rc):
        self.command = [str(binary)]
        if directory:
            self.command += ["-dir", str(directory)]
        if rc:
            self.command += ["-rc", str(rc)]
        base = pathlib.Path(directory) if directory else binary.parent
        self.save_dir = base / "saves"

    def saved_names(self):
        """Best-effort list of characters; any name can also be typed in."""
        # Sprint and Descent saves are kept in subdirectories.
        return sorted({p.stem for pattern in ("*.cs", "sprint/*.cs",
                                              "descent/*.cs")
                       for p in self.save_dir.glob(pattern)})

    def _run(self, name, command, path):
        args = self.command + ["--edit-character", name, command, str(path)]
        try:
            result = subprocess.run(args, stdin=subprocess.DEVNULL,
                                    capture_output=True, timeout=300)
        except (OSError, subprocess.TimeoutExpired) as e:
            raise CrawlError(f"Couldn't run crawl: {e}")
        if result.returncode:
            output = (result.stderr + result.stdout).decode(errors="replace")
            errors = [line for line in output.splitlines()
                      if line.startswith("Error")]
            raise CrawlError("\n".join(errors) or output[-2000:]
                             or f"crawl exited with {result.returncode}")

    def export(self, name):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "character.json"
            self._run(name, "export", path)
            return json.loads(path.read_text(encoding="utf-8",
                                             errors="replace"))

    def change(self, name, changes):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "changes.json"
            # The game's JSON reader takes UTF-8, so don't escape it.
            path.write_text(json.dumps(changes, ensure_ascii=False),
                            encoding="utf-8")
            self._run(name, "import", path)


def make_handler(crawl, token):
    class Handler(http.server.BaseHTTPRequestHandler):
        def reply(self, status, body, content_type="application/json"):
            if content_type == "application/json":
                body = json.dumps(body)
            data = body.encode()
            self.send_response(status)
            self.send_header("Content-Type", content_type + "; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def local(self):
            # Refuse other sites that resolve their own name to this address.
            host = self.headers.get("Host", "")
            port = self.server.server_address[1]
            return host in (f"127.0.0.1:{port}", f"localhost:{port}")

        def do_GET(self):
            if not self.local() or self.path != f"/?token={token}":
                self.reply(403, {"error": "Use the address printed at startup."})
                return
            page = (HERE / "index.html").read_text(encoding="utf-8")
            self.reply(200, page, "text/html")

        def do_POST(self):
            # The custom header can't be sent cross-origin without permission.
            if not self.local() or self.headers.get("X-Token") != token:
                self.reply(403, {"error": "Reload from the startup address."})
                return
            try:
                length = int(self.headers.get("Content-Length", 0))
                request = json.loads(self.rfile.read(length) or b"{}")
                if self.path == "/list":
                    self.reply(200, {"names": crawl.saved_names()})
                elif self.path == "/load":
                    self.reply(200, crawl.export(request["name"]))
                elif self.path == "/save":
                    crawl.change(request["name"], request["changes"])
                    self.reply(200, crawl.export(request["name"]))
                else:
                    self.reply(404, {"error": "No such page."})
            except CrawlError as e:
                self.reply(400, {"error": str(e)})
            except (KeyError, TypeError, ValueError) as e:
                self.reply(400, {"error": f"Bad request: {e}"})

        def log_message(self, *args):
            pass

    return Handler


def main():
    default = SOURCE / ("crawl.exe" if sys.platform == "win32" else "crawl")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--crawl", type=pathlib.Path, default=default,
                        help="console crawl binary (default: %(default)s)")
    parser.add_argument("--dir", help="crawl's -dir option, if you use one")
    parser.add_argument("--rc", help="crawl's -rc option, if you use one")
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--no-browser", action="store_true")
    args = parser.parse_args()

    binary = args.crawl.resolve()
    if not binary.is_file():
        parser.error(f"no crawl binary at {binary}; build it or use --crawl")

    token = secrets.token_urlsafe(16)
    handler = make_handler(Crawl(binary, args.dir, args.rc), token)
    # One request at a time, so two tabs can't write a save at once.
    server = http.server.HTTPServer(("127.0.0.1", args.port), handler)
    url = f"http://127.0.0.1:{server.server_address[1]}/?token={token}"
    print(f"Save editor running at {url}\nPress Ctrl-C to stop.", flush=True)
    if not args.no_browser:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
