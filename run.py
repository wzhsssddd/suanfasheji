"""浏览器与本机 Python 发块策略的连接程序，由 AI 辅助编写。"""

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import traceback
import webbrowser

import policy


class GameHandler(BaseHTTPRequestHandler):
    def send_body(self, status, content_type, data):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass  # 页面可能已经关闭或重新开局。

    def send_json(self, status, value):
        data = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_body(status, "application/json; charset=utf-8", data)

    def do_GET(self):
        if self.path == "/":
            self.send_body(200, "text/html; charset=utf-8", self.server.game_page)
        elif self.path == "/favicon.ico":
            self.send_body(204, "image/x-icon", b"")
        else:
            self.send_error(404)

    def do_POST(self):
        if self.path != "/api/piece":
            self.send_error(404)
            return
        origin = self.headers.get("Origin")
        if origin and origin != self.server.origin:
            self.send_json(403, {"error": "请通过启动程序给出的本机网址打开游戏。"})
            return
        if self.headers.get_content_type() != "application/json":
            self.send_json(415, {"error": "请求应为 JSON 格式。"})
            return
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 0 < size <= 65536:
                raise ValueError("局面请求大小无效。")
            state = json.loads(self.rfile.read(size))
            candidates = state["remainingBag"]
            if not isinstance(candidates, list) or not candidates or any(
                piece not in ("I", "J", "L", "O", "S", "T", "Z") for piece in candidates
            ):
                raise ValueError("候选方块列表无效。")
        except (ValueError, KeyError, TypeError) as error:
            self.send_json(400, {"error": str(error)})
            return

        legal = tuple(candidates)  # 策略可以在自己的输入副本上模拟或排序。
        try:
            result = policy.choose_piece(state)
            piece = result["piece"]
            if piece not in legal:
                raise ValueError(f"返回了 {piece!r}，当前可选块为 {', '.join(legal)}")
        except Exception as error:
            traceback.print_exc()
            self.send_json(422, {"error": f"choose_piece 出错：{error}"})
            return
        self.send_json(200, result)

    def log_message(self, fmt, *args):
        pass  # 每发一个块无需在终端输出一行日志。


def main():
    args = argparse.ArgumentParser(description="启动本机俄罗斯方块")
    args.add_argument("--no-browser", action="store_true", help="仅显示网址")
    options = args.parse_args()
    if type(policy.PREVIEW_COUNT) != int or not 0 <= policy.PREVIEW_COUNT <= 5:
        raise ValueError("PREVIEW_COUNT 应取 0 到 5 的整数。")
    if type(policy.USE_SEVEN_BAG) != bool:
        raise ValueError("USE_SEVEN_BAG 应为 True 或 False。")
    template = Path(__file__).with_name("tetris.html").read_text(encoding="utf-8")
    config = json.dumps({"preview": policy.PREVIEW_COUNT, "sevenBag": policy.USE_SEVEN_BAG})
    marker = '<script type="application/json" id="policy-settings">{}</script>'
    if marker not in template:
        raise ValueError("请使用 Python 接入包中配套的 tetris.html。")
    page = template.replace(marker, marker.replace("{}", config), 1).encode("utf-8")
    with ThreadingHTTPServer(("127.0.0.1", 0), GameHandler) as server:
        server.game_page = page
        server.origin = f"http://127.0.0.1:{server.server_port}"
        print(server.origin + "/", flush=True)
        print("保留此窗口即可游玩，按 Ctrl+C 结束。", flush=True)
        if not options.no_browser:
            webbrowser.open(server.origin + "/")
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
