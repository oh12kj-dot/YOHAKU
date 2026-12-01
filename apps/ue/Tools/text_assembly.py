"""Deterministic bounded assemblies in normalized envelope coordinates."""
import re

WASHBASIN = r"洗面|vanity|wash ?basin|washstand|bathroom sink"
NO_MIRROR = r"鏡なし|ミラーなし|鏡のない|鏡無し|without (?:a )?mirror|no mirror"

WASHER = r"洗濯機|洗濯乾燥機|ドラム式|washing machine|(?<!dish)washer|laundry machine"
WASHER_EXCLUDE = r"洗面台|洗面化粧|vanity|ラック|棚|rack|shelf|カバー|cover"
TOP_LOAD = r"縦型|たて型|タテ型|上開き|トップローディング|top[- ]?load|vertical"
MICROWAVE = r"電子レンジ|オーブンレンジ|microwave"
KITCHEN = (
    r"キッチン(?=$|[\s、。,.・（(：:]|幅|奥行|高さ|コンロ(?:なし|無し))"
    r"(?!\s*(?:収納|ラック|ワゴン|棚|カウンター|マット|ボード|パネル|テーブル|の|用))"
    r"|\b(?:fitted kitchen|kitchen unit|kitchenette)\b"
)

def is_washer(text):
    return re.search(WASHER, text, re.I) is not None and re.search(WASHER_EXCLUDE, text, re.I) is None

def default_size(prompt, name=""):
    """Typical outline for templates whose shape depends on proportions the small model guesses badly.
    Only axes the user did not give are replaced (the caller keeps locked axes)."""
    text = (prompt + " " + name).lower()
    if re.search(KITCHEN, prompt, re.I):
        return {0: 1800, 1: 600, 2: 900}
    if is_washer(text):
        # Japanese household washers: W~600, H~1000; front-loader D~650, top-loader D~600.
        return {0: 600, 1: 600, 2: 1000} if re.search(TOP_LOAD, text, re.I) else {0: 600, 1: 650, 2: 1000}
    if re.search(MICROWAVE, text, re.I):
        return {0: 480, 1: 380, 2: 290}
    if re.search(WASHBASIN, text, re.I):
        # Japanese rental 独立洗面台: W600-750, D450-550, counter ~800mm; with the mirror unit ~1800-1900mm.
        return {0: 600, 1: 500, 2: 900 if re.search(NO_MIRROR, text, re.I) else 1850}
    if re.search(TOILET, text, re.I):
        # Floor-mounted western toilet: W~400, D650-750; tank top ~800mm, tankless ~550mm.
        return {0: 400, 1: 650, 2: 550} if re.search(TANKLESS, text, re.I) else {0: 400, 1: 700, 2: 800}
    return {}

TOILET = r"トイレ|便器|便座|toilet"
TANKLESS = r"タンクレス|tankless"

def kitchen(text, add):
    cabinet = "wood" if re.search(r"木製|木目|木の|wood", text, re.I) else "white"
    add("plinth", [.5, .55, .045], [.96, .86, .09], "gray")
    add("cabinet body", [.5, .534, .478], [1, .932, .776], cabinet)
    for x in (1/6, .5, 5/6):
        add("cabinet door", [x, .052, .482], [.325, .032, .76], cabinet)
        add("drawer pull", [x, .024, .77], [.115, .024, .022], "gray")
    # Four countertop sections leave a recessed sink opening instead of hiding the sink in a solid slab.
    add("countertop left", [.04, .5, .92], [.08, 1, .108], "gray")
    add("countertop right", [.695, .5, .92], [.61, 1, .108], "gray")
    add("countertop front rail", [.235, .10, .92], [.31, .20, .108], "gray")
    add("countertop rear rail", [.235, .865, .92], [.31, .27, .108], "gray")
    add("sink basin", [.235, .465, .875], [.31, .53, .018], "black")
    add("faucet riser", [.235, .81, .984], [.022, .052, .032], "gray", "cylinder")
    add("faucet spout", [.235, .76, .992], [.022, .12, .016], "gray")
    if not re.search(r"コンロなし|コンロ無し|without (?:a )?stove", text, re.I):
        add("cooktop", [.80, .52, .981], [.31, .68, .014], "black")
        for x in (.727, .873):
            add("burner", [x, .51, .993], [.10, .30, .010], "gray", "cylinder")

def washing_machine(text, add):
    """Household washer. Coordinates are millimetres on the default outline; Y=0 is the front.
    Drum (default): box body, round glass door on the front, control strip. Top-load: lid on the top."""
    top = re.search(TOP_LOAD, text, re.I) is not None
    W, D, H = 600., 600. if top else 650., 1000.
    def box(role, x0, x1, y0, y1, z0, z1, material="white", shape="roundedbox"):
        add(role, [(x0 + x1) / 2 / W, (y0 + y1) / 2 / D, (z0 + z1) / 2 / H],
            [(x1 - x0) / W, (y1 - y0) / D, (z1 - z0) / H], material, shape)
    def disc(role, cx, cz, dia, y0, y1, material):
        # Cylinder with its axis pointing to the front: unrotated [dia, dia, thickness], turned 90 deg about X.
        add(role, [cx / W, (y0 + y1) / 2 / D, cz / H], [dia / W, dia / D, (y1 - y0) / H], material, "cylinder", [90, 0, 0])
    for x in (50, 550):
        for y in (60, D - 60): box("foot", x - 25, x + 25, y - 25, y + 25, 0, 20, "gray")
    if top:
        box("body", 0, W, 0, D, 20, 960)
        box("lid", 60, 540, 60, 460, 955, 985, "glass")
        box("lid handle", 240, 360, 40, 70, 960, 975, "gray")
        box("control panel", 0, W, 440, 600, 960, 1000, "gray")
        box("display", 400, 560, 436, 442, 970, 992, "screen")
        return
    box("body", 0, W, 26, D, 20, 1000)
    box("control panel", 20, 580, 16, 26, 830, 975, "gray")
    box("drawer", 40, 200, 12, 26, 880, 940)
    box("display", 380, 540, 10, 16, 895, 935, "screen")
    disc("door ring", 300, 440, 430, 11, 41, "gray")
    disc("drum interior", 300, 440, 319, 9, 25, "screen")
    disc("door glass", 300, 440, 330, 0, 30, "glass")
    disc("dial", 300, 905, 60, 8, 26, "gray")

def microwave(text, add):
    W, D, H = 480., 380., 290.
    def box(role, x0, x1, y0, y1, z0, z1, material="white", shape="roundedbox"):
        add(role, [(x0 + x1) / 2 / W, (y0 + y1) / 2 / D, (z0 + z1) / 2 / H],
            [(x1 - x0) / W, (y1 - y0) / D, (z1 - z0) / H], material, shape)
    for x in (40, 440):
        for y in (40, D - 40): box("foot", x - 15, x + 15, y - 15, y + 15, 0, 12, "gray")
    box("body", 0, W, 0, D, 12, H)
    box("door", 15, 330, 0, 14, 30, 270, "black")
    box("window", 40, 305, 0, 8, 55, 245, "glass")
    box("handle", 335, 350, 0, 20, 70, 230, "gray")
    box("control panel", 360, 470, 0, 8, 30, 270, "gray")
    box("display", 375, 455, 0, 4, 215, 250, "screen")

def toilet(text, add):
    tank = re.search(TANKLESS, text, re.I) is None
    total = 800. if tank else 550.
    def put(role, x, y, w, d, lo, hi, material="white", shape="roundedbox"):
        add(role, [x, y, (lo + hi) / 2 / total], [w, d, (hi - lo) / total], material, shape)
    # Y=0 is the front: oval bowl with seat and lid on a narrower pedestal, tank (or tankless unit) at the back.
    put("pedestal", .5, .42, .55, .50, 0, 330)
    put("bowl", .5, .37, .95, .60, 250, 400, shape="ellipsoid")
    put("seat", .5, .37, .95, .62, 395, 420, shape="ellipsoid")
    put("lid", .5, .37, .92, .60, 418, 440, shape="ellipsoid")
    put("rear body", .5, .76, .55, .30, 0, 420)
    if tank:
        put("tank", .5, .86, .90, .28, 400, 800)
        put("flush lever", .18, .71, .10, .02, 720, 740, "gray")
    else:
        put("tankless unit", .5, .84, .80, .32, 380, 550)

def washbasin(text, add):
    mirror = re.search(NO_MIRROR, text, re.I) is None
    total = 1850. if mirror else 900.
    def z(lo, hi): return (lo + hi) / 2 / total, (hi - lo) / total
    def put(role, x, y, w, d, lo, hi, material="white", shape="box"):
        c, h = z(lo, hi); add(role, [x, y, c], [w, d, h], material, shape)
    # Y=0 is the front. Cabinet on a recessed plinth, two thin doors, counter with the bowl, tap at the back.
    put("plinth", .5, .58, .96, .80, 0, 60, "gray")
    put("cabinet", .5, .56, 1, .88, 60, 760)
    for x in (.25, .75):
        put("door", x, .105, .48, .03, 80, 740)
        put("handle", x, .08, .14, .02, 690, 710, "gray", "roundedbox")
    put("counter", .5, .5, 1, 1, 750, 800, "white", "roundedbox")
    put("basin bowl", .5, .42, .62, .52, 795, 806, "gray", "ellipsoid")
    put("faucet", .5, .82, .06, .07, 800, 900, "gray", "cylinder")
    put("spout", .5, .74, .045, .12, 880, 900, "gray", "roundedbox")
    if mirror:
        put("backsplash", .5, .95, 1, .10, 800, 1120)
        put("mirror cabinet", .5, .85, 1, .30, 1100, 1750)
        put("mirror", .5, .69, .94, .02, 1130, 1720, "glass")
        put("light", .5, .83, 1, .34, 1750, 1850)
    else:
        put("backsplash", .5, .95, 1, .10, 800, 900)

def assemble(prompt, name, source_parts):
    text = (prompt + " " + name).lower()
    def has(pattern): return re.search(pattern, text, re.I) is not None
    parts=[]
    def add(role, center, size, material="wood", shape="box", rotation=None):
        parts.append(dict(role=role,center=center,size=size,material=material,shape=shape,rotation=list(rotation or [0,0,0])))
    def legs(h=.46):
        for x in (.10,.90):
            for y in (.10,.90): add("leg",[x,y,h/2],[.12,.12,h])
    if re.search(KITCHEN, prompt, re.I):
        kitchen(text, add)
        return parts
    if is_washer(text):
        washing_machine(text, add)
        return parts
    if has(MICROWAVE):
        microwave(text, add)
        return parts
    if has(WASHBASIN):
        # Before 棚/収納 and 台: "収納付き洗面台" is a washbasin. Wood only changes the cabinet and doors.
        washbasin(text, add)
        if has(r"木製|木目|木の|wood|wooden"):
            for part in parts:
                if part["role"] in ("cabinet", "door"): part["material"] = "wood"
        return parts
    if has(TOILET):
        toilet(text, add)
        return parts
    if has(r"冷蔵庫|refrigerator|fridge"):
        add("body",[.5,.54,.5],[1,.92,1],"white","roundedbox")
        add("door",[.5,.065,.70],[.96,.05,.55],"white","roundedbox")
        add("door",[.5,.065,.20],[.96,.05,.39],"white","roundedbox")
        add("handle",[.88,.022,.70],[.025,.035,.27],"gray","roundedbox")
        add("handle",[.88,.022,.20],[.025,.035,.19],"gray","roundedbox")
    elif has(r"テレビ|television|\btv\b"):
        add("housing",[.5,.50,.56],[1,.15,.78],"black","roundedbox")
        add("screen",[.5,.416,.56],[.94,.012,.70],"screen")
        add("stand",[.5,.5,.10],[.08,.12,.20],"black")
        add("base",[.5,.5,.015],[.55,1,.03],"black","roundedbox")
    elif has(r"テーブル|机|table|desk"):
        rounded=has(r"丸|円形|round|circular")
        add("top", [.5, .5, .973], [1, 1, .054], "wood", "cylinder" if rounded else "roundedbox")
        inset = .22 if rounded else .13
        for x in (inset, 1 - inset):
            for y in (inset, 1 - inset):
                add("leg", [x, y, .477], [.067, .067, .954], "wood", "cylinder" if rounded else "roundedbox")
        if rounded:
            add("underside frame", [.5, .5, .914], [.84, .84, .095], "wood", "cylinder")
        else:
            for pos in (.13, .87):
                add("apron", [.5, pos, .914], [.74, .035, .095], "wood", "roundedbox")
                add("apron", [pos, .5, .914], [.035, .74, .095], "wood", "roundedbox")
    elif has(r"椅子|いす|チェア|chair"):
        add("seat",[.5,.5,.50],[1,1,.12],"wood","roundedbox")
        add("back",[.5,.94,.77],[1,.12,.46],"wood","roundedbox")
        legs(.46)
    elif has(r"ソファ|sofa|couch"):
        armless = has(r"肘掛け?なし|肘なし|アームなし|肘掛け?のない|without arms|armless|no arm")
        span = 1. if armless else .77
        add("seat", [.5, .46, .429], [span, .89, .148], "fabric", "roundedbox")
        add("upholstered base", [.5, .5, .232], [1, 1, .266], "fabric", "roundedbox")
        add("back frame", [.5, .929, .643], [1, .142, .656], "fabric", "roundedbox")
        cushions = 3 if has(r"3人掛け|三人掛け|3[- ]seater|three[- ]seater") else 2
        for i in range(cushions):
            x = .5 - span / 2 + (i + .5) * span / cushions
            add("back", [x, .834, .739], [span / cushions - .012, .207, .522], "fabric", "roundedbox")
        if not armless:
            for x in (.064, .936):
                add("arm", [x, .46, .522], [.128, .92, .35], "fabric", "roundedbox")
        for x in (.104, .896):
            for y in (.12, .88):
                add("leg", [x, y, .054], [.055, .081, .108], "wood", "roundedbox")
    elif has(r"ベッド|ベット|寝台|\bbed\b"):
        # Y=0 is the front; the headboard stands at the back (head end).
        add("frame",[.5,.5,.15],[1,1,.18],"wood","roundedbox")
        add("mattress",[.5,.48,.32],[.96,.92,.16],"white","roundedbox")
        add("headboard",[.5,.97,.45],[1,.06,.90],"wood","roundedbox")
        for x in (.04,.96):
            for y in (.04,.96): add("leg",[x,y,.03],[.06,.06,.06])
    elif has(r"棚|収納|本棚|キャビネット|cabinet|shelf|shelves|bookcase"):
        add("side",[.025,.5,.5],[.05,1,1])
        add("side",[.975,.5,.5],[.05,1,1])
        add("back",[.5,.98,.5],[.9,.04,1])
        add("top",[.5,.5,.975],[.9,.96,.05])
        add("bottom",[.5,.5,.025],[.9,.96,.05])
        count=re.search(r"(\d+)\s*(?:段|shelves|tiers)",text)
        n=int(count.group(1)) if count else 3
        if not 1 <= n <= 12: raise ValueError("棚の段数は1〜12段で指定してください。")
        for i in range(1,n): add("shelf",[.5,.48,i/n],[.9,.92,.025])
        if has(r"扉付き|扉付|ドア付き|扉のある|扉あり|with doors?|closed cabinet") and not has(r"扉なし|ドアなし|without doors?|no doors?"):
            for x in (.27,.73):
                add("door",[x,.027,.5],[.44,.035,.90],"wood","roundedbox")
                add("handle",[x+(.16 if x<.5 else -.16),.005,.5],[.025,.01,.14],"gray","roundedbox")
    else:
        # Open-category parts must identify distinct functions; reject a generic envelope.
        if source_parts is None: return None
        if len(source_parts)<3 or any(p["size"] == [1,1,1] for p in source_parts):
            raise ValueError("対象の主要部品を識別できません。形状を詳しく説明してください。")
        for i,p in enumerate(source_parts):
            role=p.get("role", "").strip()
            if not role or len(role)>64: raise ValueError("各部品の役割を明記してください。")
            parts.append(dict(p))
        return parts
    # Explicit major materials override category defaults. Mixed material requests
    # preserve the distinction between upholstered parts and metal legs.
    metal=has(r"金属|スチール|アイアン|ステンレス|metal|steel|iron")
    wood=has(r"木製|木の|木材|無垢|wood|wooden")
    fabric=has(r"布製|布張り|ファブリック|fabric|upholster")
    if metal or wood or fabric:
        for part in parts:
            if part["role"] in ("screen","handle"): continue
            if metal and (not fabric or part["role"] in ("leg","stand","base")): part["material"]="gray"
            elif fabric and part["role"] in ("seat","back","arm"): part["material"]="fabric"
            elif wood and not metal and not fabric: part["material"]="wood"
    return parts
