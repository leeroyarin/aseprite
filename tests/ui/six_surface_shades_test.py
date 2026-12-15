"""Six Surface shade controls apply and survive closing the studio."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest  # noqa: E402


def reveal(t, get_rect):
    for _ in range(30):
        viewport = t.state()["studio"]["fieldsViewport"]
        _, y, _, h = viewport
        _, ry, _, rh = get_rect()
        if y <= ry and ry + rh <= y + h:
            return
        t.wheel(viewport[0] + 3, y + h // 2, dy=1 if ry + rh > y + h else -1)
        t.sleep(80)
    raise AssertionError("Shades control did not scroll into view")


def check(name, condition):
    assert condition, name
    print("PASS " + name)


with UiTest(timeout=60) as t:
    t.lua('''
local s = Sprite(48, 32)
app.activeSprite = s
app.command.EasymetricStudio{ action = "setupSurfaces" }
app.command.EasymetricStudio{ action = "blockLayout", width = 16, height = 16,
  depth = 16, r = 220, g = 30, b = 30 }
app.command.EasymetricStudio()
''')
    t.sleep(1000)
    if t.find(cls="PreviewEditorWindow"):
        t.lua("app.command.TogglePreview()")
        t.sleep(300)

    def checkbox():
        matches = t.find(cls="CheckBox", text="Shades")
        assert matches, "Shades checkbox missing"
        return matches[0]

    check("smooth shading is the default", not t.state()["studio"]["shadesEnabled"])
    check("default shade count is three", t.state()["studio"]["shades"] == 3)
    reveal(t, lambda: checkbox()["rect"])
    x, y, w, h = checkbox()["rect"]
    t.click(x + w // 2, y + h // 2)
    check("checkbox enables banded shading", t.state()["studio"]["shadesEnabled"])

    label = t.find(text="Shades (2-8)")[0]
    ly = label["rect"][1] + label["rect"][3] // 2
    fields = [field for field in t.find(cls="NumberField")
              if field["rect"][1] <= ly <= field["rect"][1] + field["rect"][3]]
    check("shade count field is present", len(fields) == 1)
    x, y, w, h = fields[0]["rect"]
    t.click(x + w // 2, y + h // 2)
    t.type("2")
    t.key("enter")
    check("Enter applies two shades", t.state()["studio"]["shades"] == 2)

    t.lua("app.command.EasymetricStudio()")
    t.lua("app.command.EasymetricStudio()")
    t.sleep(400)
    check("studio reopen retains the setting",
          t.state()["studio"]["shadesEnabled"] and t.state()["studio"]["shades"] == 2)
    render = lambda: t.find(cls="Button", text="&Render")[0]["rect"]
    # Render sits in the Fields footer (2026-12-05), pinned under the
    # scrolling area, so it is reachable without scrolling.
    viewport = t.state()["studio"]["fieldsViewport"]
    x, y, w, h = render()
    check("Render is pinned below the scrolling Fields", y >= viewport[1] + viewport[3])
    # Render bakes the last preview; a freshly reopened studio needs about
    # a second for its first render (the old test spent that time
    # scrolling Render into view).
    t.sleep(1500)
    t.click(x + w // 2, y + h // 2)
    t.sleep(400)
    output = t.lua('''
local layer
for _, candidate in ipairs(app.activeSprite.layers) do
  if candidate.name == "Iso_Diffuse" then layer = candidate end
end
assert(layer and layer:cel(1), "No baked Diffuse layer")
local seen = {}
local image = layer:cel(1).image
for y = 0, image.height - 1 do
  for x = 0, image.width - 1 do
    local c = image:getPixel(x, y)
    local r, g, b = app.pixelColor.rgbaR(c), app.pixelColor.rgbaG(c),
                    app.pixelColor.rgbaB(c)
    if r > 80 and g < 50 and b < 50 then seen[r] = true end
  end
end
local n = 0
for _ in pairs(seen) do n = n + 1 end
print("SHADE_LEVELS=" .. n)
''')
    check("Render bakes two shades into Iso_Diffuse", "SHADE_LEVELS=2" in output)

print("8/8 passed")
