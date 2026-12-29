// Définitions de data/gltf.hpp
#include "dataio/documents/gltf.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

#include "dataio/base64.hpp"

namespace dataio::gltf {

namespace {
/// Contenu d'un fichier ; vide (et `ok` faux) s'il est illisible.
std::vector<uint8_t> ReadBytes(const String &path, bool &ok) {
	std::ifstream in(std::string(path), std::ios::binary);
	ok = bool(in);
	if (!in)
		return {};
	return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

/// Octets d'une URI `data:…;base64,…`.
std::optional<std::vector<uint8_t>> DecodeDataUri(const String &uri) {
	const std::string_view text(uri.data(), uri.size());
	const size_t comma = text.find(',');
	if (comma == std::string_view::npos || text.substr(0, comma).find(";base64") == std::string_view::npos)
		return std::nullopt;
	return Base64Decode(text.substr(comma + 1));
}

uint32_t ReadU32(const std::vector<uint8_t> &b, size_t at) {
	return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}

/// Produit de matrices 4×4 par colonnes.
void Multiply(const float *a, const float *b, float *out) {
	for (int c = 0; c < 4; ++c)
		for (int r = 0; r < 4; ++r)
			out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
}

void LocalMatrix(const Node &n, float *m) {
	if (n.hasMatrix) {
		std::copy(n.matrix, n.matrix + 16, m);
		return;
	}
	const float x = n.rotation[0], y = n.rotation[1], z = n.rotation[2], w = n.rotation[3];
	const float r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 2 * (x * y - z * w), 1 - 2 * (x * x + z * z),
						2 * (y * z + x * w), 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
	for (int c = 0; c < 3; ++c) {
		for (int i = 0; i < 3; ++i)
			m[c * 4 + i] = r[c * 3 + i] * n.scale[c];
		m[c * 4 + 3] = 0.f;
		m[12 + c] = n.translation[c];
	}
	m[15] = 1.f;
}
} // namespace

size_t ComponentByteSize(ComponentType type) noexcept {
	switch (type) {
		case ComponentType::BYTE:
		case ComponentType::UNSIGNED_BYTE:
			return 1;
		case ComponentType::SHORT:
		case ComponentType::UNSIGNED_SHORT:
			return 2;
		case ComponentType::UNSIGNED_INT:
		case ComponentType::FLOAT:
			return 4;
	}
	return 0;
}

size_t ComponentCount(const String &type) noexcept {
	if (type == "SCALAR")
		return 1;
	if (type == "VEC2")
		return 2;
	if (type == "VEC3")
		return 3;
	if (type == "VEC4")
		return 4;
	if (type == "MAT2")
		return 4;
	if (type == "MAT3")
		return 9;
	if (type == "MAT4")
		return 16;
	return 0;
}

// ── Primitive ────────────────────────────────────────────────────────────────

int Primitive::Find(const char *attributeName) const noexcept {
	for (const Attribute &attribute : attributes)
		if (attribute.name == attributeName)
			return attribute.accessor;
	return -1;
}

// ── Document ─────────────────────────────────────────────────────────────────

Result<std::vector<float>, String> Document::ReadFloats(int accessorIndex) const {
	auto raw = Fetch(accessorIndex);
	if (raw.IsError())
		return Err(raw.Error());
	const FetchResult &fetched = raw.Value();

	std::vector<float> out;
	out.reserve(fetched.count * fetched.components);
	for (size_t element = 0; element < fetched.count; ++element) {
		const uint8_t *base = fetched.data + element * fetched.elementStride;
		for (size_t component = 0; component < fetched.components; ++component) {
			const uint8_t *at = base + component * ComponentByteSize(fetched.componentType);
			out.push_back(ToFloat(at, fetched.componentType, fetched.normalized));
		}
	}
	return Ok(std::move(out));
}

Result<std::vector<uint32_t>, String> Document::ReadIndices(int accessorIndex) const {
	auto raw = Fetch(accessorIndex);
	if (raw.IsError())
		return Err(raw.Error());
	const FetchResult &fetched = raw.Value();
	if (fetched.components != 1)
		return Err(String("glTF : un accesseur d'indices doit être SCALAR"));

	std::vector<uint32_t> out;
	out.reserve(fetched.count);
	for (size_t element = 0; element < fetched.count; ++element) {
		const uint8_t *at = fetched.data + element * fetched.elementStride;
		switch (fetched.componentType) {
			case ComponentType::UNSIGNED_BYTE:
				out.push_back(uint32_t(*at));
				break;
			case ComponentType::UNSIGNED_SHORT: {
				uint16_t value = 0;
				std::memcpy(&value, at, sizeof(value));
				out.push_back(uint32_t(value));
				break;
			}
			case ComponentType::UNSIGNED_INT: {
				uint32_t value = 0;
				std::memcpy(&value, at, sizeof(value));
				out.push_back(value);
				break;
			}
			default:
				return Err(String("glTF : type de composante d'indice non entier non signé"));
		}
	}
	return Ok(std::move(out));
}

String Document::ResolveUri(const String &uri) const {
	if (uri.IsEmpty() || baseDirectory.IsEmpty())
		return uri;
	return baseDirectory + "/" + uri;
}

Result<Document::FetchResult, String> Document::Fetch(int accessorIndex) const {
	if (accessorIndex < 0 || size_t(accessorIndex) >= accessors.size())
		return Err(String::Format("glTF : accesseur {} inexistant", accessorIndex));
	const Accessor &accessor = accessors[size_t(accessorIndex)];

	size_t components = ComponentCount(accessor.type);
	if (components == 0)
		return Err(String::Format("glTF : type d'accesseur inconnu `{}`", accessor.type.CStr()));
	size_t componentSize = ComponentByteSize(accessor.componentType);
	if (componentSize == 0)
		return Err(String("glTF : type de composante inconnu"));

	if (accessor.bufferView < 0 || size_t(accessor.bufferView) >= bufferViews.size())
		return Err(String::Format("glTF : accesseur {} sans bufferView (accesseur creux non géré)",
								  accessorIndex));
	const BufferView &view = bufferViews[size_t(accessor.bufferView)];
	if (view.buffer < 0 || size_t(view.buffer) >= buffers.size())
		return Err(String("glTF : bufferView pointant vers un tampon inexistant"));
	const Buffer &buffer = buffers[size_t(view.buffer)];
	if (buffer.data.empty())
		return Err(String::Format("glTF : tampon `{}` non chargé (appelez LoadBuffers)", buffer.uri.CStr()));

	size_t packedSize = components * componentSize;
	size_t stride = view.byteStride != 0 ? view.byteStride : packedSize;
	if (view.byteStride != 0 && view.byteStride != packedSize)
		return Err(String::Format("glTF : attributs entrelacés (byteStride {} ≠ {}) non gérés",
								  int(view.byteStride), int(packedSize)));

	size_t start = view.byteOffset + accessor.byteOffset;
	size_t needed = accessor.count == 0 ? 0 : (accessor.count - 1) * stride + packedSize;
	if (start + needed > buffer.data.size())
		return Err(String::Format("glTF : accesseur {} hors du tampon ({} octets requis, {} disponibles)",
								  accessorIndex, int(start + needed), int(buffer.data.size())));

	FetchResult result;
	result.data = buffer.data.data() + start;
	result.count = accessor.count;
	result.components = components;
	result.elementStride = stride;
	result.componentType = accessor.componentType;
	result.normalized = accessor.normalized;
	return Ok(result);
}

float Document::ToFloat(const uint8_t *at, ComponentType type, bool normalized) noexcept {
	switch (type) {
		case ComponentType::FLOAT: {
			float value = 0.f;
			std::memcpy(&value, at, sizeof(value));
			return value;
		}
		case ComponentType::UNSIGNED_BYTE:
			return normalized ? float(*at) / 255.f : float(*at);
		case ComponentType::BYTE: {
			int8_t value = 0;
			std::memcpy(&value, at, sizeof(value));
			// Spécification glTF : la borne basse d'un signé normalisé est
			// -1, obtenue en divisant par 127 puis en bornant.
			return normalized ? (float(value) / 127.f < -1.f ? -1.f : float(value) / 127.f) : float(value);
		}
		case ComponentType::UNSIGNED_SHORT: {
			uint16_t value = 0;
			std::memcpy(&value, at, sizeof(value));
			return normalized ? float(value) / 65535.f : float(value);
		}
		case ComponentType::SHORT: {
			int16_t value = 0;
			std::memcpy(&value, at, sizeof(value));
			return normalized ? (float(value) / 32767.f < -1.f ? -1.f : float(value) / 32767.f) : float(value);
		}
		case ComponentType::UNSIGNED_INT: {
			uint32_t value = 0;
			std::memcpy(&value, at, sizeof(value));
			return float(value);
		}
	}
	return 0.f;
}

namespace detail {

int NodeInt(const NodePtr &node, int fallback) noexcept {
	if (!node)
		return fallback;
	if (node->IsInt())
		return int(node->intValue);
	if (node->IsFloat())
		return int(node->floatValue);
	return fallback;
}

float NodeFloat(const NodePtr &node, float fallback) noexcept {
	if (!node)
		return fallback;
	if (node->IsInt())
		return float(node->intValue);
	if (node->IsFloat())
		return float(node->floatValue);
	return fallback;
}

String NodeStr(const NodePtr &node) {
	return (node && node->IsString()) ? node->stringValue : String();
}

bool NodeBool(const NodePtr &node, bool fallback) noexcept {
	return (node && node->IsBool()) ? node->boolValue : fallback;
}

void ReadFloatArray(const NodePtr &node, float *out, size_t count) {
	if (!node || !node->IsArray())
		return;
	for (size_t i = 0; i < count && i < node->GetSize(); ++i)
		out[i] = NodeFloat(node->At(i), out[i]);
}

std::vector<int> ReadIntArray(const NodePtr &node) {
	std::vector<int> out;
	if (!node || !node->IsArray())
		return out;
	for (size_t i = 0; i < node->GetSize(); ++i)
		out.push_back(NodeInt(node->At(i), 0));
	return out;
}

TextureRef ReadTextureRef(const NodePtr &node) {
	TextureRef ref;
	if (!node || !node->IsObject())
		return ref;
	ref.index = NodeInt(node->Get("index"), -1);
	ref.texCoord = NodeInt(node->Get("texCoord"), 0);
	return ref;
}

String ParentDirectory(const String &path) {
	size_t slash = path.Rfind('/');
	if (slash == String::NPOS)
		return String();
	return path.Substr(0, slash);
}

} // namespace detail

Result<Document, String> ParseJson(const NodePtr &root, const String &baseDirectory) {
	if (!root || !root->IsObject())
		return Err(String("glTF : racine JSON invalide (objet attendu)"));

	Document document;
	document.baseDirectory = baseDirectory;

	if (auto asset = root->Get("asset"); asset && asset->IsObject()) {
		document.version = detail::NodeStr(asset->Get("version"));
		document.generator = detail::NodeStr(asset->Get("generator"));
	}
	// La version est le seul champ que la spécification rend obligatoire ; un
	// document qui ne l'a pas n'est pas du glTF, et le lire quand même
	// donnerait des erreurs incompréhensibles plus loin.
	if (document.version.IsEmpty())
		return Err(String("glTF : champ `asset.version` manquant — ce n'est pas un document glTF 2.0"));
	if (!document.version.StartsWith("2."))
		return Err(String::Format("glTF : version {} non gérée (2.x attendue)", document.version.CStr()));

	document.defaultScene = detail::NodeInt(root->Get("scene"), -1);

	if (auto buffers = root->Get("buffers"); buffers && buffers->IsArray()) {
		for (size_t i = 0; i < buffers->GetSize(); ++i) {
			auto entry = buffers->At(i);
			Buffer buffer;
			buffer.uri = detail::NodeStr(entry ? entry->Get("uri") : nullptr);
			buffer.byteLength = size_t(detail::NodeInt(entry ? entry->Get("byteLength") : nullptr, 0));
			document.buffers.push_back(std::move(buffer));
		}
	}

	if (auto views = root->Get("bufferViews"); views && views->IsArray()) {
		for (size_t i = 0; i < views->GetSize(); ++i) {
			auto entry = views->At(i);
			BufferView view;
			view.buffer = detail::NodeInt(entry ? entry->Get("buffer") : nullptr, -1);
			view.byteOffset = size_t(detail::NodeInt(entry ? entry->Get("byteOffset") : nullptr, 0));
			view.byteLength = size_t(detail::NodeInt(entry ? entry->Get("byteLength") : nullptr, 0));
			view.byteStride = size_t(detail::NodeInt(entry ? entry->Get("byteStride") : nullptr, 0));
			document.bufferViews.push_back(view);
		}
	}

	if (auto accessors = root->Get("accessors"); accessors && accessors->IsArray()) {
		for (size_t i = 0; i < accessors->GetSize(); ++i) {
			auto entry = accessors->At(i);
			Accessor accessor;
			accessor.bufferView = detail::NodeInt(entry ? entry->Get("bufferView") : nullptr, -1);
			accessor.byteOffset = size_t(detail::NodeInt(entry ? entry->Get("byteOffset") : nullptr, 0));
			accessor.componentType =
				ComponentType(detail::NodeInt(entry ? entry->Get("componentType") : nullptr, 5126));
			accessor.count = size_t(detail::NodeInt(entry ? entry->Get("count") : nullptr, 0));
			accessor.type = detail::NodeStr(entry ? entry->Get("type") : nullptr);
			if (accessor.type.IsEmpty())
				accessor.type = "SCALAR";
			accessor.normalized = detail::NodeBool(entry ? entry->Get("normalized") : nullptr, false);
			document.accessors.push_back(std::move(accessor));
		}
	}

	if (auto meshes = root->Get("meshes"); meshes && meshes->IsArray()) {
		for (size_t i = 0; i < meshes->GetSize(); ++i) {
			auto entry = meshes->At(i);
			Mesh mesh;
			mesh.name = detail::NodeStr(entry ? entry->Get("name") : nullptr);
			if (auto primitives = entry ? entry->Get("primitives") : nullptr; primitives && primitives->IsArray()) {
				for (size_t p = 0; p < primitives->GetSize(); ++p) {
					auto primitiveNode = primitives->At(p);
					Primitive primitive;
					primitive.indices = detail::NodeInt(primitiveNode ? primitiveNode->Get("indices") : nullptr, -1);
					primitive.material = detail::NodeInt(primitiveNode ? primitiveNode->Get("material") : nullptr, -1);
					primitive.mode = detail::NodeInt(primitiveNode ? primitiveNode->Get("mode") : nullptr, 4);
					if (auto attributes = primitiveNode ? primitiveNode->Get("attributes") : nullptr;
						attributes && attributes->IsObject()) {
						for (const String &key : attributes->Keys())
							primitive.attributes.push_back(
								Attribute{key, detail::NodeInt(attributes->Get(key), -1)});
					}
					mesh.primitives.push_back(std::move(primitive));
				}
			}
			document.meshes.push_back(std::move(mesh));
		}
	}

	if (auto nodes = root->Get("nodes"); nodes && nodes->IsArray()) {
		for (size_t i = 0; i < nodes->GetSize(); ++i) {
			auto entry = nodes->At(i);
			Node node;
			node.name = detail::NodeStr(entry ? entry->Get("name") : nullptr);
			node.mesh = detail::NodeInt(entry ? entry->Get("mesh") : nullptr, -1);
			node.children = detail::ReadIntArray(entry ? entry->Get("children") : nullptr);
			detail::ReadFloatArray(entry ? entry->Get("translation") : nullptr, node.translation, 3);
			detail::ReadFloatArray(entry ? entry->Get("rotation") : nullptr, node.rotation, 4);
			detail::ReadFloatArray(entry ? entry->Get("scale") : nullptr, node.scale, 3);
			if (auto matrix = entry ? entry->Get("matrix") : nullptr; matrix && matrix->IsArray() && matrix->GetSize() == 16) {
				node.hasMatrix = true;
				detail::ReadFloatArray(matrix, node.matrix, 16);
			}
			document.nodes.push_back(std::move(node));
		}
	}

	if (auto scenes = root->Get("scenes"); scenes && scenes->IsArray()) {
		for (size_t i = 0; i < scenes->GetSize(); ++i) {
			auto entry = scenes->At(i);
			Scene scene;
			scene.name = detail::NodeStr(entry ? entry->Get("name") : nullptr);
			scene.nodes = detail::ReadIntArray(entry ? entry->Get("nodes") : nullptr);
			document.scenes.push_back(std::move(scene));
		}
	}

	if (auto materials = root->Get("materials"); materials && materials->IsArray()) {
		for (size_t i = 0; i < materials->GetSize(); ++i) {
			auto entry = materials->At(i);
			Material material;
			material.name = detail::NodeStr(entry ? entry->Get("name") : nullptr);
			material.doubleSided = detail::NodeBool(entry ? entry->Get("doubleSided") : nullptr, false);
			material.normalTexture = detail::ReadTextureRef(entry ? entry->Get("normalTexture") : nullptr);
			if (auto pbr = entry ? entry->Get("pbrMetallicRoughness") : nullptr; pbr && pbr->IsObject()) {
				detail::ReadFloatArray(pbr->Get("baseColorFactor"), material.baseColor, 4);
				material.metallic = detail::NodeFloat(pbr->Get("metallicFactor"), 1.f);
				material.roughness = detail::NodeFloat(pbr->Get("roughnessFactor"), 1.f);
				material.baseColorTexture = detail::ReadTextureRef(pbr->Get("baseColorTexture"));
				material.metallicRoughnessTexture = detail::ReadTextureRef(pbr->Get("metallicRoughnessTexture"));
			}
			document.materials.push_back(std::move(material));
		}
	}

	if (auto images = root->Get("images"); images && images->IsArray()) {
		for (size_t i = 0; i < images->GetSize(); ++i) {
			auto entry = images->At(i);
			Image image;
			image.name = detail::NodeStr(entry ? entry->Get("name") : nullptr);
			image.uri = detail::NodeStr(entry ? entry->Get("uri") : nullptr);
			image.bufferView = detail::NodeInt(entry ? entry->Get("bufferView") : nullptr, -1);
			document.images.push_back(std::move(image));
		}
	}

	if (auto textures = root->Get("textures"); textures && textures->IsArray()) {
		for (size_t i = 0; i < textures->GetSize(); ++i) {
			auto entry = textures->At(i);
			Texture texture;
			texture.source = detail::NodeInt(entry ? entry->Get("source") : nullptr, -1);
			texture.sampler = detail::NodeInt(entry ? entry->Get("sampler") : nullptr, -1);
			document.textures.push_back(texture);
		}
	}

	return Ok(std::move(document));
}

Result<std::vector<uint8_t>, String> Document::ReadImage(int imageIndex) const {
	if (imageIndex < 0 || size_t(imageIndex) >= images.size())
		return Err(String("glTF : image hors des bornes"));
	const Image &image = images[size_t(imageIndex)];
	if (image.bufferView >= 0) {
		if (size_t(image.bufferView) >= bufferViews.size())
			return Err(String("glTF : vue de tampon d'image hors des bornes"));
		const BufferView &view = bufferViews[size_t(image.bufferView)];
		if (view.buffer < 0 || size_t(view.buffer) >= buffers.size())
			return Err(String("glTF : tampon d'image hors des bornes"));
		const std::vector<uint8_t> &data = buffers[size_t(view.buffer)].data;
		if (view.byteOffset > data.size() || view.byteLength > data.size() - view.byteOffset)
			return Err(String("glTF : image embarquée tronquée"));
		return Ok(std::vector<uint8_t>(data.begin() + long(view.byteOffset), data.begin() + long(view.byteOffset + view.byteLength)));
	}
	if (image.uri.StartsWith("data:")) {
		if (auto bytes = DecodeDataUri(image.uri))
			return Ok(std::move(*bytes));
		return Err(String("glTF : image `data:` invalide"));
	}
	bool readable = false;
	std::vector<uint8_t> bytes = image.uri.IsEmpty() ? std::vector<uint8_t>{} : ReadBytes(ResolveUri(image.uri), readable);
	if (!readable)
		return Err(String::Format("glTF : image illisible `{}`", image.uri.CStr()));
	return Ok(std::move(bytes));
}

std::vector<MeshInstance> Document::Instances() const {
	std::vector<MeshInstance> out;
	std::vector<int> roots;
	const int scene = defaultScene >= 0 ? defaultScene : 0;
	if (size_t(scene) < scenes.size())
		roots = scenes[size_t(scene)].nodes;
	struct Step {
		int node;
		MeshInstance at;
	};
	std::vector<Step> stack;
	for (auto it = roots.rbegin(); it != roots.rend(); ++it)
		stack.push_back({*it, {}});
	// Un document fautif peut former une boucle : chaque nœud n'est visité qu'une fois.
	std::vector<bool> seen(nodes.size(), false);
	while (!stack.empty()) {
		const Step step = stack.back();
		stack.pop_back();
		if (step.node < 0 || size_t(step.node) >= nodes.size() || seen[size_t(step.node)])
			continue;
		seen[size_t(step.node)] = true;
		const Node &node = nodes[size_t(step.node)];
		float local[16];
		LocalMatrix(node, local);
		MeshInstance here;
		Multiply(step.at.world, local, here.world);
		here.mesh = node.mesh;
		if (node.mesh >= 0 && size_t(node.mesh) < meshes.size())
			out.push_back(here);
		for (auto it = node.children.rbegin(); it != node.children.rend(); ++it)
			stack.push_back({*it, here});
	}
	if (out.empty() && roots.empty())
		for (size_t i = 0; i < meshes.size(); ++i) {
			MeshInstance here;
			here.mesh = int(i);
			out.push_back(here);
		}
	return out;
}

Option<String> LoadBuffers(Document &document) {
	for (Buffer &buffer : document.buffers) {
		if (!buffer.data.empty())
			continue;
		if (buffer.uri.IsEmpty())
			return Some(String("glTF : tampon sans `uri` ni données embarquées"));
		if (buffer.uri.StartsWith("data:")) {
			auto bytes = DecodeDataUri(buffer.uri);
			if (!bytes || bytes->size() < buffer.byteLength)
				return Some(String("glTF : tampon `data:` invalide ou tronqué"));
			buffer.data = std::move(*bytes);
			continue;
		}

		String path = document.ResolveUri(buffer.uri);
		bool readable = false;
		std::vector<uint8_t> bytes = ReadBytes(path, readable);
		if (!readable)
			return Some(String::Format("glTF : tampon illisible `{}`", path.CStr()));
		buffer.data = std::move(bytes);
		if (buffer.byteLength != 0 && buffer.data.size() < buffer.byteLength)
			return Some(String::Format("glTF : tampon `{}` tronqué ({} octets, {} annoncés)", path.CStr(),
									   int(buffer.data.size()), int(buffer.byteLength)));
	}
	return NONE;
}

Result<Document, String> LoadFile(const String &path, bool loadBuffers) {
	bool readable = false;
	const std::vector<uint8_t> bytes = ReadBytes(path, readable);
	if (!readable)
		return Err(String::Format("glTF : {} illisible", path.CStr()));

	// Conteneur `.glb` : en-tête de 12 octets, morceau JSON puis morceau binaire.
	size_t jsonAt = 0, jsonSize = bytes.size(), binaryAt = 0, binarySize = 0;
	if (bytes.size() >= 20 && std::memcmp(bytes.data(), "glTF", 4) == 0) {
		jsonSize = 0;
		for (size_t at = 12; at + 8 <= bytes.size();) {
			const size_t size = ReadU32(bytes, at), kind = ReadU32(bytes, at + 4);
			at += 8;
			if (size > bytes.size() - at)
				return Err(String::Format("glTF : {} tronqué", path.CStr()));
			if (kind == 0x4E4F534Au && jsonSize == 0) // « JSON »
				jsonAt = at, jsonSize = size;
			else if (kind == 0x004E4942u && binarySize == 0) // « BIN »
				binaryAt = at, binarySize = size;
			at += (size + 3) & ~size_t(3);
		}
	}
	String text(reinterpret_cast<const char *>(bytes.data() + jsonAt), jsonSize);
	JsonDocument json;
	if (auto error = json.DecodeStr(text); error.IsSome())
		return Err(String::Format("glTF : {} : {}", path.CStr(), error.Unwrap().Format().CStr()));

	auto document = ParseJson(json.GetRoot(), detail::ParentDirectory(path));
	if (document.IsError())
		return Err(String::Format("{} : {}", path.CStr(), document.Error().CStr()));

	Document loaded = std::move(document).Unwrap();
	if (binarySize > 0 && !loaded.buffers.empty() && loaded.buffers[0].uri.IsEmpty())
		loaded.buffers[0].data.assign(bytes.begin() + long(binaryAt), bytes.begin() + long(binaryAt + binarySize));
	if (loadBuffers)
		if (auto error = LoadBuffers(loaded); error.IsSome())
			return Err(error.Unwrap());
	return Ok(std::move(loaded));
}

} // namespace dataio::gltf
