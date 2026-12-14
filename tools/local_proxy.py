#!/usr/bin/env python3
"""Minimal loopback HTTP/HTTPS CONNECT proxy used to give the adb-connected tablet
temporary internet access (for MIUI 'Install via USB' verification) through
`adb reverse tcp:8888 tcp:8888` + `settings put global http_proxy 127.0.0.1:8888`.
Local-only: binds 127.0.0.1. Not part of the Limitless runtime."""
import socket
import sys
import threading

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8888


def pipe(a: socket.socket, b: socket.socket) -> None:
    try:
        while True:
            data = a.recv(65536)
            if not data:
                break
            b.sendall(data)
    except Exception:
        pass
    finally:
        for s in (a, b):
            try:
                s.shutdown(socket.SHUT_RDWR)
            except Exception:
                pass


def handle(conn: socket.socket) -> None:
    remote = None
    try:
        conn.settimeout(20)
        buf = b""
        while b"\r\n\r\n" not in buf:
            d = conn.recv(4096)
            if not d:
                conn.close()
                return
            buf += d
            if len(buf) > 65536:
                conn.close()
                return
        head, rest = buf.split(b"\r\n\r\n", 1)
        lines = head.split(b"\r\n")
        method, target, _ver = lines[0].split(b" ", 2)
        if method == b"CONNECT":
            host, port = target.decode().rsplit(":", 1)
            remote = socket.create_connection((host, int(port)), timeout=15)
            remote.settimeout(None)
            conn.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
            if rest:
                remote.sendall(rest)
        else:
            url = target.decode()
            if not url.startswith("http://"):
                conn.sendall(b"HTTP/1.1 400 Bad Request\r\n\r\n")
                conn.close()
                return
            hostport, _, path = url[7:].partition("/")
            path = "/" + path
            if ":" in hostport:
                host, port = hostport.rsplit(":", 1)
                port = int(port)
            else:
                host, port = hostport, 80
            remote = socket.create_connection((host, port), timeout=15)
            remote.settimeout(None)
            new_head = lines[0].replace(target, path.encode(), 1)
            out = [new_head] + lines[1:] + [b"", b""]
            remote.sendall(b"\r\n".join(out) + rest)
        conn.settimeout(None)
        t1 = threading.Thread(target=pipe, args=(conn, remote), daemon=True)
        t2 = threading.Thread(target=pipe, args=(remote, conn), daemon=True)
        t1.start()
        t2.start()
        t1.join()
        t2.join()
    except Exception:
        pass
    finally:
        for s in (conn, remote):
            if s is not None:
                try:
                    s.close()
                except Exception:
                    pass


def main() -> None:
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((HOST, PORT))
    srv.listen(64)
    print(f"proxy listening on {HOST}:{PORT}", flush=True)
    while True:
        c, _ = srv.accept()
        threading.Thread(target=handle, args=(c,), daemon=True).start()


if __name__ == "__main__":
    main()
