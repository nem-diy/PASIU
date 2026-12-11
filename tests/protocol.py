from base64 import b64decode
from contextlib import ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from xml.etree import ElementTree
import concurrent.futures
import os
import socket
import struct
import subprocess
import sys
import threading


SCAN_IMAGE = b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAMCAgICAgMCAgIDAwMDBAYEBAQEBAgGBgUGCQgKCgkICQkKDA8MCgsOCwkJDRENDg8QEBEQ"
    "CgwSExIQEw8QEBD/wAALCAAgACABAREA/8QAFgABAQEAAAAAAAAAAAAAAAAAAAgJ/8QAGhAAAgIDAAAAAAAAAAAAAAAAABcBY2SRof/a"
    "AAgBAQAAPwDQZl5EbDLyI2GXkRsMvIjZKDLv6GXf0Mu/oZd/ST2Xf0Mu/oZd/Qy7+knsvInYZeROwy8idhl5E7P/2Q=="
)


def attribute(tag, name, value):
    return bytes([tag]) + struct.pack(">H", len(name)) + name + struct.pack(">H", len(value)) + value


class Devices(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def reply(self, status, body=b"", headers=()):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        operation = struct.unpack_from(">H", body, 2)[0]
        if self.path == "/":
            assert operation == 0x4002
            assert b"printer-uri-supported" in body and b"device-uri" in body
            reply = body[:2] + b"\x00\x00" + body[4:8] + b"\x04"
            reply += attribute(0x45, b"printer-uri-supported", b"ipp://localhost/printers/office")
            reply += attribute(0x21, b"printer-type", struct.pack(">I", 0x20000))
            reply += attribute(0x42, b"printer-name", b"Office USB")
            reply += attribute(0x45, b"device-uri", b"usb://Acme/Office")
            reply += b"\x04" + attribute(0x45, b"printer-uri-supported", b"ipp://server/classes/remote")
            reply += attribute(0x42, b"printer-name", b"Remote queue")
            reply += attribute(0x45, b"device-uri", b"socket://remote:9100")
            self.reply(200, reply + b"\x03", [("Content-Type", "application/ipp")])
            return
        if self.path == "/classes/remote":
            self.server.offline_probed = True
            assert operation == 0x000B and b"printer-is-accepting-jobs" in body
            reply = body[:2] + b"\x00\x00" + body[4:8] + b"\x04"
            reply += attribute(0x22, b"printer-is-accepting-jobs", b"\x00")
            self.reply(200, reply + b"\x03", [("Content-Type", "application/ipp")])
            return
        if self.path in ("/ipp/print", "/printers/office"):
            if operation == 0x0002:
                quality = attribute(0x23, b"print-quality", struct.pack(">i", 4 if self.server.layout_jobs == 0 else 5))
                if self.path == "/printers/office":
                    assert quality in body
                else:
                    assert b"print-quality" not in body
                resolution = struct.pack(">iiB", 600, 600, 3)
                assert b"printer-resolution\x00\x09" + resolution in body
                assert b"iso_a4_210x297mm" in body and b"print-scaling" in body
                assert b"%PDF-" in body and body.rstrip().endswith(b"%%EOF")
                reply = body[:2] + b"\x00\x00" + body[4:8] + b"\x02"
                reply += attribute(0x21, b"job-id", struct.pack(">I", 42))
                self.server.printed = True
                if self.path == "/printers/office":
                    self.server.layout_jobs += 1
                self.reply(200, reply + b"\x03", [("Content-Type", "application/ipp")])
                return
            assert operation == 0x000B
            assert b"printer-resolution-default" in body
            assert b"printer-resolution-supported" in body
            resolution = lambda dpi: struct.pack(">iiB", dpi, dpi, 3)
            reply = body[:2] + b"\x00\x00" + body[4:8] + b"\x04"
            reply += attribute(0x42, b"printer-name", b"Mock 600")
            reply += attribute(0x49, b"document-format-supported", b"application/pdf")
            reply += attribute(0x44, b"print-scaling-supported", b"none")
            reply += attribute(0x44, b"media-supported", b"iso_a4_210x297mm")
            reply += attribute(0x44, b"", b"iso_a5_148x210mm")
            reply += attribute(0x44, b"media-default", b"iso_a4_210x297mm")
            assert b"print-quality-supported" in body and b"print-quality-default" in body
            reply += attribute(0x23, b"print-quality-supported", struct.pack(">i", 5))
            reply += attribute(0x23, b"", struct.pack(">i", 3))
            reply += attribute(0x23, b"", struct.pack(">i", 4))
            reply += attribute(0x23, b"print-quality-default", struct.pack(">i", 4))
            assert b"media-left-margin-supported" in body
            reply += attribute(0x21, b"media-left-margin-supported", struct.pack(">i", 0))
            reply += attribute(0x21, b"", struct.pack(">i", 300))
            reply += attribute(0x21, b"media-right-margin-supported", struct.pack(">i", 440))
            reply += attribute(0x32, b"printer-resolution-default", resolution(600))
            reply += attribute(0x32, b"printer-resolution-supported", resolution(300))
            reply += attribute(0x32, b"", resolution(600))
            reply += attribute(0x32, b"", resolution(1200))
            self.reply(200, reply + b"\x03", [("Content-Type", "application/ipp")])
            return
        assert self.path == "/eSCL/ScanJobs"
        xml = ElementTree.fromstring(body)
        assert xml.find(".//{*}ColorMode").text == "Grayscale8"
        assert xml.find(".//{*}DocumentFormat").text == "image/jpeg"
        assert xml.find(".//{*}XResolution").text == "300"
        assert xml.find(".//{*}YResolution").text == "300"
        self.server.scanned = True
        self.reply(201, headers=[("Location", "/eSCL/ScanJobs/gray")])

    def do_GET(self):
        if self.path == "/eSCL/ScannerCapabilities":
            def discrete(value):
                return f"""<DiscreteResolution><XResolution>{value}</XResolution>
                            <YResolution>{value}</YResolution></DiscreteResolution>"""

            rgb_range = """<ResolutionRange><XResolutionRange><Min>300</Min><Max>600</Max>
                           <Step>5</Step></XResolutionRange><YResolutionRange><Min>300</Min>
                           <Max>600</Max><Step>5</Step></YResolutionRange></ResolutionRange>"""
            xml = f"""<ScannerCapabilities><Platen><PlatenInputCaps>
                        <MaxWidth>2550</MaxWidth><MaxHeight>3508</MaxHeight>
                        <SettingProfiles><SettingProfile>
                          <ColorModes><ColorMode>RGB24</ColorMode></ColorModes>
                          <DocumentFormats><DocumentFormatExt>image/png</DocumentFormatExt></DocumentFormats>
                          <SupportedResolutions>{rgb_range}</SupportedResolutions>
                        </SettingProfile><SettingProfile>
                          <ColorModes><ColorMode>Grayscale8</ColorMode></ColorModes>
                          <DocumentFormats><DocumentFormat>image/jpeg</DocumentFormat></DocumentFormats>
                          <SupportedResolutions><DiscreteResolutions>{discrete(100)}{discrete(300)}
                          </DiscreteResolutions></SupportedResolutions>
                        </SettingProfile></SettingProfiles>
                      </PlatenInputCaps></Platen></ScannerCapabilities>"""
            self.reply(200, xml.encode(), [("Content-Type", "text/xml")])
        else:
            assert self.path == "/eSCL/ScanJobs/gray/NextDocument"
            self.reply(200, SCAN_IMAGE, [("Content-Type", "image/jpeg")])

    def do_DELETE(self):
        assert self.path == "/eSCL/ScanJobs/gray"
        self.reply(200)


def listen():
    listener = socket.socket()
    listener.settimeout(30)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    return listener


def raw_job(listener):
    connection, _address = listener.accept()
    with connection, connection.makefile("rb") as stream:
        connection.settimeout(10)
        data = stream.read()
    assert data.startswith(b"%PDF-") and data.rstrip().endswith(b"%%EOF")


def lpd_job(listener):
    connection, _address = listener.accept()
    with connection, connection.makefile("rb") as stream:
        connection.settimeout(10)
        assert stream.readline() == b"\x02office\n"
        connection.sendall(b"\0")

        def transfer(command):
            header = stream.readline()
            assert header[0:1] == command
            size, name = header[1:].rstrip(b"\n").split(b" ", 1)
            connection.sendall(b"\0")
            body = stream.read(int(size))
            assert stream.read(1) == b"\0"
            connection.sendall(b"\0")
            return name, body

        control_name, control = transfer(b"\x02")
        data_name, data = transfer(b"\x03")
        assert control_name.startswith(b"cfA") and data_name.startswith(b"dfA")
        assert control_name[3:] == data_name[3:]
        assert b"\nl" + data_name + b"\n" in control
        assert data.startswith(b"%!PS-Adobe-3.0") and data.rstrip().endswith(b"%%EOF")


def main():
    (test,) = sys.argv[1:]
    with ExitStack() as stack:
        server = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", 0), Devices))
        server.layout_jobs = 0
        server.offline_probed = False
        server.scanned = False
        server.printed = False
        service = threading.Thread(target=server.serve_forever, daemon=True)
        service.start()
        stack.callback(server.shutdown)
        raw = stack.enter_context(listen())
        lpd = stack.enter_context(listen())
        with concurrent.futures.ThreadPoolExecutor() as pool:
            raw_result = pool.submit(raw_job, raw)
            lpd_result = pool.submit(lpd_job, lpd)
            subprocess.run(
                [test, str(server.server_port), str(raw.getsockname()[1]), str(lpd.getsockname()[1])],
                env={**os.environ, "QT_QPA_PLATFORM": "offscreen"},
                check=True, timeout=35,
            )
            raw_result.result()
            lpd_result.result()
        assert server.scanned and server.printed
        if sys.platform.startswith("linux") and not test.lower().endswith(".exe"):
            assert server.offline_probed and server.layout_jobs == 2
    print("Loopback files were fully received and verified")


if __name__ == "__main__":
    main()
