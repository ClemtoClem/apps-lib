#include "voxel/palette.hpp"

#include <algorithm>
#include <fstream>

namespace voxel {

namespace fs = std::filesystem;

std::shared_ptr<const BlockPalette::Maps> BlockPalette::Get() const {
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_maps;
}

void BlockPalette::Set(std::shared_ptr<const Maps> maps) {
	std::lock_guard<std::mutex> lock(m_mutex);
	m_maps = std::move(maps);
}

void BlockPalette::Index(Maps &m, const BlockRegistry &blocks) {
	m.runtime.assign(m.names.size(), kAir);
	m.world.assign(blocks.Count(), kAir);
	m.identity = m.names.size() >= blocks.Count();
	for (size_t i = 0; i < m.names.size(); ++i) {
		const BlockId id = blocks.Find(m.names[i]);
		m.runtime[i] = id;
		if (id < m.world.size() && (id != kAir || i == 0))
			m.world[id] = static_cast<BlockId>(i);
		m.identity &= size_t(id) == i;
	}
}

bool BlockPalette::Load(const fs::path &file, BlockRegistry &blocks) {
	std::ifstream in(file);
	if (!in)
		return false;
	auto m = std::make_shared<Maps>();
	for (std::string line; std::getline(in, line);) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		m->names.push_back(std::move(line));
	}
	if (m->names.empty() || m->names.size() > 0xFFFF)
		return false;
	for (const std::string &name : m->names)
		(void)blocks.FindOrCreate(name);
	Index(*m, blocks);
	Set(std::move(m));
	return true;
}

void BlockPalette::Reset(const BlockRegistry &blocks, std::span<const std::string> excluded) {
	auto m = std::make_shared<Maps>();
	for (const BlockDef &d : blocks.All())
		if (std::ranges::find(excluded, d.name) == excluded.end())
			m->names.push_back(d.name);
	Index(*m, blocks);
	Set(std::move(m));
}

bool BlockPalette::Sync(const BlockRegistry &blocks) {
	const std::shared_ptr<const Maps> cur = Get();
	if (cur->synced == blocks.Count())
		return false; // aucun bloc nouveau depuis le dernier indexage
	auto m = std::make_shared<Maps>(*cur);
	const size_t before = m->names.size();
	core::RobinMap<std::string, uint8_t, core::Hasher<std::string>> known;
	for (const std::string &n : m->names)
		known.InsertOrAssign(n, uint8_t{1});
	for (const BlockDef &d : blocks.All())
		if (!known.Find(d.name))
			m->names.push_back(d.name);
	m->synced = blocks.Count();
	Index(*m, blocks);
	const bool grown = m->names.size() != before;
	Set(std::move(m));
	return grown;
}

bool BlockPalette::Save(const fs::path &file) const {
	const std::shared_ptr<const Maps> m = Get();
	const fs::path tmp = file.string() + ".tmp";
	{
		std::ofstream out(tmp, std::ios::binary);
		for (const std::string &n : m->names)
			out << n << '\n';
		if (!out)
			return false;
	}
	std::error_code ec;
	fs::rename(tmp, file, ec);
	return !ec;
}

void BlockPalette::ToRuntime(std::span<BlockId> ids) const {
	const std::shared_ptr<const Maps> m = Get();
	if (m->identity)
		return;
	for (BlockId &id : ids)
		id = id < m->runtime.size() ? m->runtime[id] : kAir;
}

void BlockPalette::ToWorld(std::span<BlockId> ids) const {
	const std::shared_ptr<const Maps> m = Get();
	if (m->identity)
		return;
	for (BlockId &id : ids)
		id = id < m->world.size() ? m->world[id] : kAir;
}

size_t BlockPalette::Size() const { return Get()->names.size(); }

} // namespace voxel
