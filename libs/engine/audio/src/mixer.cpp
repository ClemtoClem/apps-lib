#include "audio/mixer.hpp"

#include <algorithm>
#include <cmath>

namespace audio {

namespace {
constexpr ParamInfo kStripInfos[Strip::kCount] = {
	{"volume", 0.f, 2.f, 1.f, ParamScale::Fader, ParamUnit::Gain},
	{"pan", -1.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Pan},
	{"mute", 0.f, 1.f, 0.f, ParamScale::Toggle, ParamUnit::None},
	{"solo", 0.f, 1.f, 0.f, ParamScale::Toggle, ParamUnit::None},
};
constexpr ParamInfo kSendInfos[1] = {{"amount", 0.f, 1.f, 1.f, ParamScale::Fader, ParamUnit::Gain}};
} // namespace

std::span<const ParamInfo> Strip::Infos() noexcept { return kStripInfos; }
std::span<const ParamInfo> Send::Infos() noexcept { return kSendInfos; }

Strip::Strip(float sampleRate) : m_rate(sampleRate), m_params(std::make_shared<ParamSet>(kStripInfos)), m_left(1.f, 0.008f), m_right(1.f, 0.008f), m_meter(sampleRate) {}

void Strip::Process(float *left, float *right, size_t frames, bool audible) noexcept {
	const float gain = audible && !Muted() ? m_params->Get(kVolume) : 0.f, pan = m_params->Get(kPan);
	// Balance : le centre laisse le signal intact, chaque bord n'éteint que le côté opposé.
	m_left.SetTarget(gain * std::min(1.f, 1.f - pan));
	m_right.SetTarget(gain * std::min(1.f, 1.f + pan));
	if (!m_primed) {
		m_left.Jump(m_left.Target());
		m_right.Jump(m_right.Target());
		m_primed = true;
	}
	for (size_t i = 0; i < frames; ++i) {
		left[i] *= m_left.Next(m_rate);
		right[i] *= m_right.Next(m_rate);
	}
	m_meter.Process(left, right, frames);
}

void MixGraph::Compensation::Apply(float *left, float *right, size_t frames) noexcept {
	if (delay == 0)
		return;
	for (size_t i = 0; i < frames; ++i) {
		lines[0].Write(left[i]);
		lines[1].Write(right[i]);
		left[i] = lines[0].Tap(float(delay));
		right[i] = lines[1].Tap(float(delay));
	}
}

Result<std::shared_ptr<MixGraph>, std::string> MixGraph::Build(std::vector<Channel> channels, float sampleRate) {
	if (channels.empty())
		return Err(std::string("graphe de mixage sans master"));
	if (!channels[0].sends.empty())
		return Err(std::string("le master ne peut pas avoir de départ"));
	auto graph = std::make_shared<MixGraph>();
	const size_t count = channels.size();
	std::vector<size_t> incoming(count, 0);
	graph->m_nodes.resize(count);
	for (size_t c = 0; c < count; ++c) {
		Channel &in = channels[c];
		if (!in.strip)
			return Err("canal " + std::to_string(c) + " sans tranche");
		Node &node = graph->m_nodes[c];
		node.strip = std::move(in.strip);
		for (std::shared_ptr<Effect> &fx : in.inserts)
			if (fx)
				node.inserts.push_back(std::move(fx));
		for (Send &send : in.sends) {
			if (send.target >= count)
				return Err("canal " + std::to_string(c) + " : départ vers un canal inconnu");
			++incoming[send.target];
			Edge edge;
			edge.target = send.target;
			edge.rate = sampleRate;
			edge.params = send.params ? std::move(send.params) : std::make_shared<ParamSet>(kSendInfos);
			node.edges.push_back(std::move(edge));
		}
	}
	// Tri topologique (Kahn) : un canal attend tous ceux qui l'alimentent.
	std::vector<size_t> ready;
	for (size_t c = count; c-- > 0;)
		if (incoming[c] == 0)
			ready.push_back(c);
	while (!ready.empty()) {
		const size_t c = ready.back();
		ready.pop_back();
		graph->m_order.push_back(c);
		for (const Edge &e : graph->m_nodes[c].edges)
			if (--incoming[e.target] == 0)
				ready.push_back(e.target);
	}
	if (graph->m_order.size() != count)
		return Err(std::string("cycle dans les départs de la table de mixage"));

	// Latences : chaque entrée est retardée pour s'aligner sur la plus lente du canal d'arrivée.
	std::vector<size_t> input(count, 0), output(count, 0);
	for (const size_t c : graph->m_order) {
		output[c] = input[c];
		for (const auto &fx : graph->m_nodes[c].inserts)
			output[c] += fx->Latency();
		for (const Edge &e : graph->m_nodes[c].edges)
			input[e.target] = std::max(input[e.target], output[c]);
	}
	const auto setup = [](Compensation &comp, size_t delay) {
		comp.delay = delay;
		for (DelayLine &line : comp.lines)
			line = DelayLine(delay + 1);
	};
	for (size_t c = 0; c < count; ++c) {
		setup(graph->m_nodes[c].direct, input[c]);
		for (Edge &e : graph->m_nodes[c].edges)
			setup(e.align, input[e.target] - output[c]);
	}
	graph->m_latency = output[0];
	return Ok(std::move(graph));
}

void MixGraph::Begin(size_t frames) noexcept {
	for (Node &n : m_nodes) {
		std::fill_n(n.trackLeft.data(), frames, 0.f);
		std::fill_n(n.trackRight.data(), frames, 0.f);
		std::fill_n(n.left.data(), frames, 0.f);
		std::fill_n(n.right.data(), frames, 0.f);
	}
}

void MixGraph::Add(size_t channel, const float *left, const float *right, size_t frames) noexcept {
	Node &n = m_nodes[channel < m_nodes.size() ? channel : 0];
	for (size_t i = 0; i < frames; ++i) {
		n.trackLeft[i] += left[i];
		n.trackRight[i] += right[i];
	}
}

void MixGraph::Process(size_t frames, const Transport &transport) noexcept {
	// Solo : on entend le canal choisi, ce qui l'alimente et le chemin qui le mène au master.
	bool anySolo = false;
	for (size_t c = 1; c < m_nodes.size(); ++c) {
		Node &n = m_nodes[c];
		n.before = n.after = n.strip->Soloed();
		anySolo = anySolo || n.before;
	}
	m_nodes[0].before = m_nodes[0].after = false;
	if (anySolo) {
		for (const size_t c : m_order)
			for (const Edge &e : m_nodes[c].edges)
				m_nodes[e.target].after = m_nodes[e.target].after || m_nodes[c].after;
		for (auto it = m_order.rbegin(); it != m_order.rend(); ++it)
			for (const Edge &e : m_nodes[*it].edges)
				m_nodes[*it].before = m_nodes[*it].before || m_nodes[e.target].before;
	}
	for (const size_t c : m_order) {
		Node &n = m_nodes[c];
		n.direct.Apply(n.trackLeft.data(), n.trackRight.data(), frames);
		for (size_t i = 0; i < frames; ++i) {
			n.left[i] += n.trackLeft[i];
			n.right[i] += n.trackRight[i];
		}
		for (const auto &fx : n.inserts)
			fx->Process(n.left.data(), n.right.data(), frames, transport);
		n.strip->Process(n.left.data(), n.right.data(), frames, c == 0 || !anySolo || n.before || n.after);
		for (Edge &e : n.edges) {
			// Un canal gardé seulement pour nourrir le solo ne doit pas fuir vers les autres.
			const bool open = !anySolo || n.after || m_nodes[e.target].before;
			e.gain.SetTarget(open ? e.params->Get(0) : 0.f);
			if (!e.primed) {
				e.gain.Jump(e.gain.Target());
				e.primed = true;
			}
			std::array<float, kBlockFrames> left, right;
			for (size_t i = 0; i < frames; ++i) {
				const float g = e.gain.Next(e.rate);
				left[i] = n.left[i] * g;
				right[i] = n.right[i] * g;
			}
			e.align.Apply(left.data(), right.data(), frames);
			Node &to = m_nodes[e.target];
			for (size_t i = 0; i < frames; ++i) {
				to.left[i] += left[i];
				to.right[i] += right[i];
			}
		}
	}
}

void MixGraph::Reset() noexcept {
	for (Node &n : m_nodes) {
		for (const auto &fx : n.inserts)
			fx->Reset();
		for (DelayLine &line : n.direct.lines)
			line.Clear();
		for (Edge &e : n.edges)
			for (DelayLine &line : e.align.lines)
				line.Clear();
	}
}

} // namespace audio
