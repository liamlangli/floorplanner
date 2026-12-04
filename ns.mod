schema = "ns.mod/v2"
name = "floor_plan"
display_name = "Floor Plan"
version = "0.1.0"
type = "app"
icon = "res/icon.png"
target = "exec"
source = "src"
assets = ["res/font/gensen.json", "res/font/gensen.webp", "res/font/allo", "res/residents"]

[[targets]]
name = "floor_plan"
entry = "main.ns"
default = true
