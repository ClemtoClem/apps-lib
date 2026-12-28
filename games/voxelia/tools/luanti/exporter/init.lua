-- Mod Luanti : écrit dans le dossier du monde tout ce que les mods chargés ont déclaré, puis arrête le serveur.
-- Lancé par luanti_import.py ; les fonctions et les boucles sont laissées de côté.

local function Plain(value, seen, depth)
	local kind = type(value)
	if kind == "string" then
		return value
	elseif kind == "boolean" then
		return value
	elseif kind == "number" then
		if value ~= value or value == math.huge or value == -math.huge then
			return nil
		end
		return value
	elseif kind == "function" then
		return depth <= 2 and "<function>" or nil
	elseif kind ~= "table" or seen[value] or depth > 12 then
		return nil
	end
	seen[value] = true
	local out, count, largest = {}, 0, 0
	for k, v in pairs(value) do
		if type(k) == "number" and k % 1 == 0 and k > 0 then
			count, largest = count + 1, math.max(largest, k)
		end
	end
	local list = count > 0 and largest <= count + 8
	for k, v in pairs(value) do
		local plain = Plain(v, seen, depth + 1)
		if plain ~= nil then
			if list and type(k) == "number" then
				out[k] = plain
			elseif type(k) == "string" or type(k) == "number" then
				list = false
				out[tostring(k)] = plain
			end
		end
	end
	if list then
		for i = 1, largest do
			out[i] = out[i] == nil and "" or out[i]
		end
	else -- clés mêlées : toutes en texte
		local mixed = {}
		for k, v in pairs(out) do
			mixed[tostring(k)] = v
		end
		out = mixed
	end
	seen[value] = nil
	return out
end

local function Quote(s)
	return '"' .. s:gsub('[%c"\\\127]', function(c)
		return string.format("\\u%04x", c:byte())
	end) .. '"'
end

local function Write(value, out)
	local kind = type(value)
	if kind == "string" then
		out[#out + 1] = Quote(value)
	elseif kind == "number" then
		out[#out + 1] = value % 1 == 0 and math.abs(value) < 1e15 and string.format("%d", value) or string.format("%.6g", value)
	elseif kind == "boolean" then
		out[#out + 1] = tostring(value)
	elseif #value > 0 then
		out[#out + 1] = "["
		for i, v in ipairs(value) do
			if i > 1 then out[#out + 1] = "," end
			Write(v, out)
		end
		out[#out + 1] = "]"
	else
		out[#out + 1] = "{"
		local first = true
		for k, v in pairs(value) do
			if not first then out[#out + 1] = "," end
			first = false
			out[#out + 1] = Quote(k) .. ":"
			Write(v, out)
		end
		out[#out + 1] = "}"
	end
end

local function Definitions(list)
	local out = {}
	for name, def in pairs(list) do
		if name ~= "" and type(name) == "string" then
			-- Les défauts viennent d'une métatable : les champs utiles sont lus un à un.
			local copy = {}
			for k, v in pairs(def) do copy[k] = v end
			for _, k in ipairs({"drawtype", "paramtype", "paramtype2", "walkable", "stack_max", "light_source", "type", "mod_origin", "description"}) do
				if copy[k] == nil then copy[k] = def[k] end
			end
			out[name] = Plain(copy, {}, 0)
		end
	end
	return out
end

local function Recipes()
	local out = {}
	for name in pairs(core.registered_items) do
		for _, r in ipairs(name ~= "" and core.get_all_craft_recipes(name) or {}) do
			out[#out + 1] = {method = r.method, width = r.width, items = Plain(r.items, {}, 1), output = r.output}
		end
	end
	return out
end

local function Fuels()
	local out = {}
	for name in pairs(core.registered_items) do
		if name ~= "" then
			local fuel = core.get_craft_result({method = "fuel", width = 1, items = {name}})
			if fuel.time > 0 then out[name] = fuel.time end
		end
	end
	return out
end

local function Cooking()
	local out = {}
	for name in pairs(core.registered_items) do
		if name ~= "" then
			local cooked = core.get_craft_result({method = "cooking", width = 1, items = {name}})
			if cooked.time > 0 and not cooked.item:is_empty() then
				out[#out + 1] = {input = name, output = cooked.item:to_string(), time = cooked.time}
			end
		end
	end
	return out
end

core.after(0, function()
	local mods = {}
	for _, name in ipairs(core.get_modnames()) do
		mods[name] = core.get_modpath(name)
	end
	local data = {
		mods = mods,
		nodes = Definitions(core.registered_nodes),
		tools = Definitions(core.registered_tools),
		items = Definitions(core.registered_craftitems),
		entities = Definitions(core.registered_entities),
		biomes = Plain(core.registered_biomes, {}, 0),
		decorations = Plain(core.registered_decorations, {}, 0),
		ores = Plain(core.registered_ores, {}, 0),
		aliases = Plain(core.registered_aliases, {}, 0),
		recipes = Recipes(),
		fuels = Fuels(),
		cooking = Cooking(),
	}
	local out = {}
	Write(data, out)
	core.safe_file_write(core.get_worldpath() .. "/export.json", table.concat(out))
	core.log("action", "voxelia_exporter: done")
	core.request_shutdown()
end)
