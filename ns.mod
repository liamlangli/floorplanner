schema = "ns.mod/v2"
name = "floor_plan"
display_name = "Floor Plan"
version = "0.1.0"
type = "app"
icon = "res/app-icon.png"
target = "exec"
source = "src"
assets = ["res/game-icons.png", "res/font/gensen.json", "res/font/gensen.webp", "res/font/allo", "res/resident-portraits", "res/brief-paper-grain.png"]

[[targets]]
name = "floor_plan"
entry = "main.ns"
default = true
