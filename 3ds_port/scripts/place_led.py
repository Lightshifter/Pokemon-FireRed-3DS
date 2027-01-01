from pathlib import Path
objs = Path("build/link.rsp")
items = objs.read_text().split()
items = [x for x in items if not x.endswith("3ds_led_alerts.o") and not x.endswith("ledpad.o")]
items.append("build/3ds_led_alerts.o")
items.append("build/ledpad.o")
objs.write_text(" ".join(items))
