"""The traffic's made-up operators and destinations, and their atlas T_TrafficNames (AI traffic plan stage 5). Every name
here is invented for the game: no real company, maker or service. Rows 0..15 are operators painted on the sides of
vans, lorries, coaches and buses (in the livery's second colour on its main colour); rows 16..23 are the buses'
destination displays (amber, lit). The game picks a row with Custom Primitive Data 6 (Tools/traffic/kit.py).

    python3 Tools/traffic/names.py      writes Data/RideUK/Traffic/names.png (2048 x 3072, white text on clear)
"""
import os

ROWS = 24
ROW_ASPECT = 16.0          # each row is 2048 x 128
TEXT_ASPECT = 6.0          # the text sits in the row's middle 6:1, so a long board shows it at a sensible size

OPERATORS = [
    "Pikestone Parcels",            # 0  vans
    "Swinsty Dale Dairies",          # 1  vans, rigids
    "Curlewmoor Freight",             # 2  lorries
    "Brackenfold Removals",       # 3  luton vans
    "Ribble & Lune Haulage",      # 4  lorries
    "Fellgarth Plumbing",          # 5  vans
    "Throstlenest Coaches",           # 6  coaches
    "Ghyllside Rider",             # 7  buses
    "Scarthwaite Buses",          # 8  buses
    "Greystang Builders",         # 9  vans, tippers
    "Hagg Lane Hire",            # 10 vans
    "Niddholme Fresh Foods",           # 11 rigids, artics
    "Hollinbeck Travel",               # 12 coaches
    "Kettlesing Joinery",         # 13 vans
    "Tarnbrook Logistics",            # 14 artics
    "Foldside Farm Supplies",         # 15 rigids, vans
]
DESTINATIONS = [
    "Town Centre",          # 16
    "Railway Station",      # 17
    "Market Place",         # 18
    "Village Circular",     # 19
    "Hospital",             # 20
    "Not In Service",       # 21
    "Bus Station",          # 22
    "Park & Ride",          # 23
]
DEST_ROW0 = 16


def main():
    from PIL import Image, ImageDraw, ImageFont
    W, H = 2048, 128
    img = Image.new("RGBA", (W, H * ROWS), (255, 255, 255, 0))
    d = ImageDraw.Draw(img)
    bold = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
    for i, text in enumerate(OPERATORS + DESTINATIONS):
        box_w = int(H * TEXT_ASPECT) - 24
        size = 96
        while size > 20:
            f = ImageFont.truetype(bold, size)
            l, t, r, b = d.textbbox((0, 0), text, font=f)
            if r - l <= box_w and b - t <= H * 0.72:
                break
            size -= 2
        l, t, r, b = d.textbbox((0, 0), text, font=f)
        x = (W - (r - l)) // 2 - l
        y = i * H + (H - (b - t)) // 2 - t
        d.text((x, y), text, font=f, fill=(255, 255, 255, 255))
    out = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "Data", "RideUK", "Traffic")
    os.makedirs(out, exist_ok=True)
    img.save(os.path.join(out, "names.png"))
    print("names.png:", len(OPERATORS), "operators,", len(DESTINATIONS), "destinations")


if __name__ == "__main__":
    main()
