"""Exercise NewBeep's embedded carousel writer offline. No user media or network."""
import ast, io, os, sys, ssl, tempfile, types
from pathlib import Path
from unittest.mock import patch
from contextlib import redirect_stdout

root = Path(__file__).resolve().parents[1]
code = compile((root/"assets/instagram.py").read_text("utf8"), "carousel", "exec")
stub = types.ModuleType("parth_dl")
stub.get_info = lambda _: {"entries":[{"kind":"video","formats":[{"url":"https://test.cdninstagram.com/test"}]}]}
class Body(io.BytesIO):
    def read(self, n=-1):
        assert 0 < n <= 65536
        return super().read(n)

with tempfile.TemporaryDirectory() as temp:
    prefix = Path(temp)/"cache"
    for complete in (False, True):
        raw = b"media"*90000
        response = Body(raw)
        response.headers = {"Content-Length":str(len(raw)+(0 if complete else 1))}
        def get(req,context,timeout):
            assert context.check_hostname and context.verify_mode == ssl.CERT_REQUIRED
            return response
        with patch.dict(sys.modules,parth_dl=stub),patch.dict(os.environ,SSL_CERT_FILE=str(root/"assets/cacert.pem")), \
             patch("urllib.request.urlopen",get),patch.object(sys,"argv",["test","https://www.instagram.com/p/test/",str(prefix)]), \
             patch.object(sys,"path",list(sys.path)),redirect_stdout(io.StringIO()):
            exec(code,{})
        assert not list(Path(temp).glob("*.part"))
        assert response.closed
        result=Path(temp)/"cache_01.mp4"
        assert result.exists()==complete
        if complete: assert result.read_bytes()==raw
print("PASS: verified TLS context, bounded reads, truncated body discarded, complete file identical")

video = b"\x00\x00\x00\x14ftypisom"+b"a"*65536
with tempfile.TemporaryDirectory() as temp:
    prefix=Path(temp)/"reel"
    for case in ("preview-first","public-page","private","no-module"):
        def get(req,context,timeout):
            if req.host=="www.instagram.com":
                page=b'<meta property="og:video" content="https://test.cdninstagram.com/movie">' if case=="public-page" else b'<html>Sign in</html>'
                return io.BytesIO(page)
            assert req.host=="test.cdninstagram.com"
            body=Body(b"<html>not a video</html>" if "thumb" in req.full_url else video)
            body.headers={"Content-Type":"application/octet-stream"}
            return body
        stub.get_info=lambda _: {"entries":[{"kind":"video","formats":[{"url":"https://test.cdninstagram.com/thumb"},{"url":"https://test.cdninstagram.com/movie"}]}]} if case=="preview-first" else {}
        with patch.dict(sys.modules,parth_dl=None if case=="no-module" else stub),patch.dict(os.environ,SSL_CERT_FILE=str(root/"assets/cacert.pem")),patch("urllib.request.urlopen",get),patch.object(sys,"argv",["test","https://www.instagram.com/reel/abc/",str(prefix),"reel"]),patch.object(sys,"path",list(sys.path)),redirect_stdout(io.StringIO()):
            status=0
            try: exec(code,{})
            except SystemExit as exc: status=exc.code
        result=Path(temp)/"reel_01.mp4"
        if case in ("private","no-module"):
            assert status==(21 if case=="no-module" else 22) and not result.exists()
        else:
            assert status==0 and result.read_bytes()==video
            result.unlink()
print("PASS: alternate formats, public HTML, private reel and missing module")
