"""Pack the three fixed web resources into the executable, no runtime Python."""
from pathlib import Path
import sys
root = Path(__file__).resolve().parents[1]
with Path(sys.argv[1]).open("w", encoding="ascii") as out:
    for name, filename in [("index_html", "index.html"), ("app_js","app.js"), ("style_css","style.css")]:
        data = (root/"web"/filename).read_bytes()
        print("static const unsigned char "+name+"[]={", file=out)
        for i in range(0,len(data),32):
            print(",".join(str(x) for x in data[i:i+32])+",", file=out)
        print("};", file=out)
