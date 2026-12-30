// Archives (ZIP/JAR/APK, 7z, RAR, TAR, ISO…), via foundation.archive.
#include "bin_util.hpp"

#include <algorithm>
#include <format>

#include <archive/archive.hpp>

namespace rea::detail {

namespace {

bool EndsWith(std::string_view s, std::string_view suffix) { return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix; }

std::string Trim(std::string_view s) {
	while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
		s.remove_suffix(1);
	while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
		s.remove_prefix(1);
	return std::string(s);
}

void ParseJarManifest(Binary &out, const std::string &text) {
	size_t pos = 0;
	while (pos < text.size()) {
		size_t end = text.find('\n', pos);
		if (end == std::string::npos)
			end = text.size();
		std::string line = Trim(std::string_view(text).substr(pos, end - pos));
		pos = end + 1;
		// Continuation : ligne commençant par un espace.
		while (pos < text.size() && text[pos] == ' ') {
			end = text.find('\n', pos);
			if (end == std::string::npos)
				end = text.size();
			line += Trim(std::string_view(text).substr(pos, end - pos));
			pos = end + 1;
		}
		const size_t colon = line.find(':');
		if (colon == std::string::npos)
			continue;
		const std::string key = Trim(std::string_view(line).substr(0, colon));
		const std::string value = Trim(std::string_view(line).substr(colon + 1));
		if (key == "Main-Class")
			out.SetMetadata("jar", "main_class", value);
		else if (key == "Implementation-Title" || key == "Bundle-Name" || key == "Name")
			out.SetMetadata("jar", "title", value);
		else if (key == "Implementation-Version" || key == "Bundle-Version")
			out.SetMetadata("jar", "version", value);
		else if (key == "Created-By")
			out.SetMetadata("jar", "created_by", value);
		else if (key == "Class-Path")
			out.SetMetadata("jar", "class_path", value);
		else if (key == "Multi-Release")
			out.SetMetadata("jar", "multi_release", value);
	}
}

} // namespace

void ParseArchive(Binary &out) {
	archive::Bytes bytes = out.Raw();
	auto opened = archive::Archive::FromBytes(std::move(bytes));
	if (opened.IsError()) {
		out.AddWarning("archive illisible : " + std::string(opened.Error().Describe()));
		out.SetFormat(BinaryFormat::Raw, "archive non reconnue");
		return;
	}
	archive::Archive &arc = opened.Value();
	const auto &entries = arc.Entries();
	bool hasAndroidManifest = false, hasJarManifest = false, hasClass = false, hasFlutter = false, hasNativeLib = false;
	size_t fileCount = 0, dexCount = 0, classCount = 0, nativeLibCount = 0;
	uint64_t totalSize = 0;
	std::string firstDex, nativeLibs;
	for (const archive::EntryInfo &e : entries) {
		if (e.IsDirectory())
			continue;
		const std::string path(e.path.c_str(), e.path.size());
		++fileCount;
		totalSize += e.size;
		BinaryEntity entity;
		entity.kind = "file";
		entity.name = path;
		entity.size = e.size;
		entity.detail = std::string(e.method.c_str(), e.method.size()) + (e.encrypted ? " [chiffré]" : "");
		out.AddEntity(std::move(entity));
		if (path == "AndroidManifest.xml")
			hasAndroidManifest = true;
		if (path == "META-INF/MANIFEST.MF")
			hasJarManifest = true;
		if (EndsWith(path, ".dex") && path.find('/') == std::string::npos) {
			++dexCount;
			if (firstDex.empty())
				firstDex = path;
		}
		if (EndsWith(path, ".class")) {
			hasClass = true;
			++classCount;
			std::string name = path.substr(0, path.size() - 6);
			for (char &c : name)
				if (c == '/')
					c = '.';
			out.AddEntity({"class", name, 0, 0, "class file in archive"});
		}
		if (path.find("flutter_assets/") != std::string::npos || EndsWith(path, "libflutter.so")) {
			hasFlutter = true;
			out.SetMetadata("archive", "flutter", "true");
		}
		if (path.starts_with("lib/") && EndsWith(path, ".so")) {
			hasNativeLib = true;
			++nativeLibCount;
			nativeLibs += (nativeLibs.empty() ? "" : ", ") + path;
			out.AddDependency({path, "native-library"});
		}
	}
	out.SetMetadata("archive", "format", archive::FormatName(arc.GetFormat()));
	out.SetMetadata("archive", "entry_count", std::to_string(fileCount));
	out.SetMetadata("archive", "total_uncompressed", std::to_string(totalSize));
	out.SetMetadata("archive", "has_encrypted_entries", arc.HasEncryptedEntries() ? "true" : "false");
	// Détection de la signature APK v2/v3 (bloc magique en fin de fichier).
	const std::string_view raw = out.BytesAt(0);
	const bool sigBlock = raw.find("APK Sig Block 42") != std::string_view::npos;
	if (hasAndroidManifest) {
		out.SetFormat(BinaryFormat::Apk, "Android package");
		out.SetArchitecture(Arch::Unknown, "dalvik");
		out.SetBits(32, true);
		out.SetMetadata("apk", "entry_count", std::to_string(fileCount));
		out.SetMetadata("apk", "dex_count", std::to_string(dexCount));
		if (hasFlutter)
			out.SetMetadata("apk", "flutter", "true");
		if (hasNativeLib)
			out.SetMetadata("apk", "native_libs", nativeLibs);
		if (auto manifest = arc.Read("AndroidManifest.xml"); manifest.IsOk()) {
			ParseAndroidManifest(out, manifest.Value());
		} else {
			out.AddWarning("manifeste Android illisible");
		}
		if (!firstDex.empty()) {
			if (auto dex = arc.Read(firstDex); dex.IsOk()) {
				ParseDexBytes(out, dex.Value());
				out.SetFormat(BinaryFormat::Apk, "Android package");
				out.SetArchitecture(Arch::Unknown, "dalvik");
				out.SetBits(32, true);
				out.SetMetadata("apk", "dex_count", std::to_string(dexCount));
				if (hasFlutter)
					out.SetMetadata("apk", "flutter", "true");
				if (hasNativeLib)
					out.SetMetadata("apk", "native_libs", nativeLibs);
			} else {
				out.AddWarning("DEX principal illisible");
			}
		}
		SecurityReport sec = out.Security();
		for (const archive::EntryInfo &e : entries) {
			const std::string path(e.path.c_str(), e.path.size());
			if (path.starts_with("META-INF/") && (EndsWith(path, ".RSA") || EndsWith(path, ".DSA") || EndsWith(path, ".EC")))
				sec.signedBinary = true;
		}
		if (sigBlock) {
			sec.signedBinary = true;
			out.SetMetadata("apk", "signature_scheme", "v2/v3");
		} else if (sec.signedBinary) {
			out.SetMetadata("apk", "signature_scheme", "v1");
		}
		if (sec.signedBinary && sec.signer.empty())
			sec.signer = "APK signature";
		out.SetSecurity(std::move(sec));
		out.SetStripped(false);
		return;
	}
	if (hasClass || hasJarManifest) {
		out.SetFormat(BinaryFormat::Jar, "Java archive");
		out.SetArchitecture(Arch::Unknown, "jvm");
		out.SetBits(32, false);
		out.SetMetadata("jar", "class_count", std::to_string(classCount));
		if (hasJarManifest) {
			if (auto manifest = arc.Read("META-INF/MANIFEST.MF"); manifest.IsOk()) {
				const auto &b = manifest.Value();
				ParseJarManifest(out, std::string(reinterpret_cast<const char *>(b.data()), b.size()));
			}
		}
		return;
	}
	out.SetFormat(BinaryFormat::Archive, std::string(archive::FormatName(arc.GetFormat())));
	out.SetArchitecture(Arch::Unknown, "archive");
	out.SetBits(8, true);
	out.SetStripped(false);
}

} // namespace rea::detail
