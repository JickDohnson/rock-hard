"""Makes the app's pictures from logo.png (1024 x 1024): python3 make_icon.py <folder>
icon.png for PengVIn's Mods page, icon.rgba (256 x 256, round) for the phone, label.rgba for its name there.
logo.png is Rock Hard's own highway, posed and rendered by the game."""
import os, sys
from PIL import Image, ImageDraw
im = Image.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "logo.png")).convert("RGB").resize((256, 256), Image.LANCZOS)
im.save(sys.argv[1] + "/icon.png")
edge = Image.new("L", (1024, 1024), 0); ImageDraw.Draw(edge).ellipse((0, 0, 1023, 1023), fill=255)
im.putalpha(edge.resize((256, 256), Image.LANCZOS)); open(sys.argv[1] + "/icon.rgba", "wb").write(im.tobytes())
# The app's name for the pill under the phone's apps: label.rgba, 184 x 64, as in grid.h. Like the game's own: slate, plain
# letters, and all of it a ninth taller than wide, which the phone's screen evens out.
from PIL import ImageFont
w, h, f, tall = 184, 64, 4, 1.11
pill = Image.new("RGBA", (w * f, round(h * f / tall)), (0, 0, 0, 0)); g = ImageDraw.Draw(pill)
g.rounded_rectangle((0, 0, pill.width - 1, pill.height - 1), radius=pill.height // 2, fill=(47, 53, 62, 255))
g.rounded_rectangle((f, f, pill.width - 1 - f, pill.height - 1 - f), radius=pill.height // 2 - f, fill=(62, 70, 80, 255))
font = ImageFont.truetype("AdwaitaSans-Regular.ttf", 28 * f); font.set_variation_by_axes([28, 450])
g.text((pill.width / 2, pill.height / 2), "Rock Hard", font=font, fill=(232, 235, 240, 255), anchor="mm")
open(sys.argv[1] + "/label.rgba", "wb").write(pill.resize((w, h), Image.LANCZOS).tobytes())
