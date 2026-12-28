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
            mode = state["dealerMode"]
            if mode not in policy.COMMANDS:
                raise ValueError("未知的发块策略。")
            depth = state.get("depth", 1)
            if mode == "minimax" and (type(depth) is not int or not 1 <= depth <= 3):
                raise ValueError("搜索回合数应为 1 至 3 的整数。")
            if mode == "minimax" and (
                state["active"] is not None or state["next"] != []
                or state["hold"] is not None or state["canHold"] is not False
            ):
                raise ValueError("对抗发块需要空闲盘面，且必须关闭预览和暂存。")
            k, counts, lines = state["bagK"], state["bagCounts"], state["lines"]
            if type(k) is not int or not 0 <= k <= policy.MAX_K:
                raise ValueError(f"K 应为 0 到 {policy.MAX_K} 的整数。")
            if type(lines) is not int or not 0 <= lines < 150:
                raise ValueError("累计消行数无效。")
            if not isinstance(counts, list) or len(counts) != len(policy.TYPES) or any(
                type(n) is not int or not (0 <= n <= k if k else n == 1) for n in counts
            ):
                raise ValueError("方块剩余数量无效。")
            legal = [t for t, n in zip(policy.TYPES, counts) if n]
            if not legal or state["remainingBag"] != legal:
                raise ValueError("候选方块与剩余数量不一致。")
        except (ValueError, KeyError, TypeError) as error:
            self.send_json(400, {"error": str(error)})
            return

        try:
            piece = policy.choose_piece(state)
            if piece not in legal:
                raise ValueError(f"返回了 {piece!r}，当前可选块为 {', '.join(legal)}")
        except Exception as error:
            traceback.print_exc()
            self.send_json(422, {"error": f"choose_piece 出错：{error}"})
            return
        self.send_json(200, {"piece": piece})

    def log_message(self, fmt, *args):
        pass  # 每发一个块无需在终端输出一行日志。


def main():
    args = argparse.ArgumentParser(description="启动本机俄罗斯方块")
    args.add_argument("--no-browser", action="store_true", help="仅显示网址")
    options = args.parse_args()
    if policy.DEALER_MODE not in policy.COMMANDS:
        raise ValueError("DEALER_MODE 应取 minimax 或 random。")
    if type(policy.PREVIEW_COUNT) != int or not 0 <= policy.PREVIEW_COUNT <= 5:
        raise ValueError("PREVIEW_COUNT 应取 0 到 5 的整数。")
    if type(policy.BAG_K) is not int or not 0 <= policy.BAG_K <= policy.MAX_K:
        raise ValueError(f"BAG_K 应为 0 到 {policy.MAX_K} 的整数。")
    template = Path(__file__).with_name("tetris.html").read_text(encoding="utf-8")
    config = json.dumps({
        "dealerMode": policy.DEALER_MODE, "preview": policy.PREVIEW_COUNT,
        "bagK": policy.BAG_K, "maxK": policy.MAX_K,
    })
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
