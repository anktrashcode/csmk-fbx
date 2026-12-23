extends "res://modkit/models/gltf.gd"

func parse(path):
	var game = OS.get_executable_path().get_base_dir()
	var helper = game.plus_file("modkit/tools/fbx.exe")
	if not File.new().file_exists(helper):
		error = "FBX support needs modkit/tools/fbx.exe"
		return null
	if not path.begins_with("res://mods/") or not IO.local(path.substr(6)) or '"' in path:
		error = "Expected an FBX file in a mod folder"
		return null
	var source = game.plus_file(path.substr(6))
	var temp = OS.get_user_data_dir().plus_file("modkit-%d-%d.glb" % [OS.get_process_id(), OS.get_ticks_usec()])
	if File.new().file_exists(temp):
		error = "FBX temporary file already exists"
		return null
	var output = []
	var result = OS.execute(helper, [source, temp], true, output, true, false)
	var model = null
	if result == 0:
		model = .parse(temp)
	else:
		error = "FBX conversion failed (%d) %s" % [result, PoolStringArray(output).join("").strip_edges()]
	if File.new().file_exists(temp):
		Directory.new().remove(temp)
	return model
