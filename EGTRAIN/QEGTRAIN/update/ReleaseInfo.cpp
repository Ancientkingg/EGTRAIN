#include "update/ReleaseInfo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSysInfo>
#include <QStringList>
#include <cmath>

namespace {

void setError(QString* error, const QString& message) {
	if (error)
		*error = message;
}

// The notes keep their line structure: line ends are LF, trailing spaces are gone and a run of blank lines is one.
QString normalizedNotes(QString notes) {
	notes.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	notes.replace(QLatin1Char('\r'), QLatin1Char('\n'));
	notes.replace(QRegularExpression(QStringLiteral("[ \\t]+(?=\\n|$)")), QString());
	notes.replace(QRegularExpression(QStringLiteral("\\n{3,}")), QStringLiteral("\n\n"));
	return notes.trimmed();
}

// The ends of the paragraphs, list items and fenced blocks of the notes, in order. A line that is not blank, a heading, a
// list item or a fence continues the paragraph or list item before it. Headings are left out, so that a cut never ends
// on one.
QList<qsizetype> blockEnds(const QString& notes) {
	static const QRegularExpression heading(QStringLiteral("^ {0,3}#{1,6}(?: |$)"));
	static const QRegularExpression listItem(QStringLiteral("^ *(?:[-*+]|\\d{1,9}[.)])(?: |$)"));
	static const QRegularExpression fence(QStringLiteral("^ {0,3}(```|~~~)"));
	QList<qsizetype> ends;
	QString openFence;
	bool open = false;
	qsizetype lineStart = 0;
	for (const QString& line : notes.split(QLatin1Char('\n'))) {
		const qsizetype previousEnd = lineStart - 1;
		lineStart += line.size() + 1;
		const QRegularExpressionMatch fenceMatch = fence.match(line);
		if (!openFence.isEmpty()) {
			if (fenceMatch.hasMatch() && fenceMatch.captured(1) == openFence) {
				openFence.clear();
				ends.append(lineStart - 1);
			}
			continue;
		}
		const bool item = listItem.match(line).hasMatch();
		if (line.isEmpty() || item || fenceMatch.hasMatch() || heading.match(line).hasMatch()) {
			if (open)
				ends.append(previousEnd);
			open = item;
			openFence = fenceMatch.captured(1);
		} else {
			open = true;
		}
	}
	if (open || !openFence.isEmpty())
		ends.append(notes.size());
	return ends;
}

// Cuts long notes after the last paragraph or list item that fits, never after a heading, and points to the release
// page. When not even the first paragraph fits, it is kept whole.
QString shortenedNotes(const QString& notes) {
	constexpr int kMaxNotesLength = 360;
	if (notes.size() <= kMaxNotesLength)
		return notes;
	const QList<qsizetype> ends = blockEnds(notes);
	qsizetype cut = ends.isEmpty() ? notes.size() : ends.first();
	for (const qsizetype end : ends)
		if (end <= kMaxNotesLength)
			cut = end;
	if (cut == notes.size())
		return notes;
	return notes.left(cut) + QStringLiteral("\n\nThe full notes are on the release page.");
}

QString releaseNotes(const QJsonObject& object) {
	return shortenedNotes(normalizedNotes(object.value(QStringLiteral("body")).toString()));
}

// The package names that each distribution key accepts. %1 stands for the release version.
struct AssetPattern {
	const char* distribution;
	const char* name;
};

constexpr AssetPattern kAssetPatterns[] = {
	{"windows-x64", "QEGTRAIN-windows-x64.zip"},
	{"windows-x64", "EGTRAIN-Portable-%1-x64.zip"},
	{"windows-x64-installer", "EGTRAIN-Setup-%1-x64.exe"},
	{"macos-arm64", "QEGTRAIN-macos-arm64.zip"},
	{"macos-arm64", "EGTRAIN-%1-macOS-arm64.dmg"},
	{"linux-x86_64", "QEGTRAIN-linux-x86_64.AppImage"}};

bool matchesAssetPattern(const AssetPattern& pattern, const QString& name, const QString& version) {
	return QString::fromLatin1(pattern.name).replace(QStringLiteral("%1"), version) == name;
}

// True when the name fits a pattern of any distribution for this release version.
bool isKnownPackageName(const QString& name, const QString& version) {
	for (const AssetPattern& pattern : kAssetPatterns)
		if (matchesAssetPattern(pattern, name, version))
			return true;
	return false;
}

// True when text is not empty and holds only letters, digits, ".", "_" and "-".
bool isPlainReleaseName(const QString& text) {
	static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9._-]+$"));
	return plain.match(text).hasMatch();
}

void setManifestError(QString* error, const QString& message) {
	if (error)
		*error = message;
}

// Reads the optional package file list of a manifest entry. Backslashes
// become forward slashes. Every path must be relative, free of drive and
// stream colons and of empty, "." and ".." segments, and the list must name
// QEGTRAIN.exe. A missing key is an empty list.
bool parseManifestFiles(const QJsonObject& entry, QStringList* files) {
	constexpr int kMaxFiles = 4096;
	constexpr int kMaxPathLength = 260;
	files->clear();
	const QString key = QStringLiteral("files");
	if (!entry.contains(key))
		return true;
	const QJsonValue raw = entry.value(key);
	if (!raw.isArray() || raw.toArray().size() > kMaxFiles)
		return false;
	for (const auto& value : raw.toArray()) {
		if (!value.isString())
			return false;
		const QString path = value.toString().replace(QLatin1Char('\\'), QLatin1Char('/'));
		if (path.isEmpty() || path.size() > kMaxPathLength || path.contains(QLatin1Char(':'))
			|| path.contains(QChar(0)))
			return false;
		for (const QString& segment : path.split(QLatin1Char('/'))) {
			if (segment.isEmpty() || segment == QLatin1String(".") || segment == QLatin1String(".."))
				return false;
		}
		files->append(path);
	}
	return files->contains(QStringLiteral("QEGTRAIN.exe"));
}

} // namespace

const ReleaseAsset* StableRelease::asset(const QString& name) const {
	for (const ReleaseAsset& candidate : assets)
		if (candidate.name == name)
			return &candidate;
	return nullptr;
}

QString updateDistributionKey() {
#if defined(Q_OS_MACOS)
	const QString architecture = QSysInfo::currentCpuArchitecture().toLower();
	return architecture == QStringLiteral("arm64") || architecture == QStringLiteral("aarch64")
		? QStringLiteral("macos-arm64")
		: QString();
#elif defined(Q_OS_WIN)
	const QString architecture = QSysInfo::currentCpuArchitecture().toLower();
	return architecture == QStringLiteral("x86_64") || architecture == QStringLiteral("amd64")
		? QStringLiteral("windows-x64")
		: QString();
#elif defined(Q_OS_LINUX)
	const QString architecture = QSysInfo::currentCpuArchitecture().toLower();
	return architecture == QStringLiteral("x86_64") || architecture == QStringLiteral("amd64")
		? QStringLiteral("linux-x86_64")
		: QString();
#else
	return {};
#endif
}

QString updateManifestAssetName() {
	return QStringLiteral("update-manifest.json");
}

bool isUpdateAssetName(const QString& distribution, const QString& name, const QString& version) {
	if (version.isEmpty())
		return false;
	for (const AssetPattern& pattern : kAssetPatterns)
		if (distribution == QLatin1String(pattern.distribution) && matchesAssetPattern(pattern, name, version))
			return true;
	return false;
}

bool releaseHasUpdatePackage(const StableRelease& release, const QString& distribution) {
	const QString version = formatSemanticVersion(release.version);
	for (const ReleaseAsset& asset : release.assets)
		if (isUpdateAssetName(distribution, asset.name, version))
			return true;
	return false;
}

bool isExpectedReleaseAssetUrl(const QString& tag, const QString& name, const QUrl& url, const QString& base) {
	// The whole encoded address is compared, so another scheme, host, port, user, path, query or fragment differs.
	return isPlainReleaseName(tag) && isPlainReleaseName(name) && url.isValid()
		&& url.toString(QUrl::FullyEncoded) == QStringLiteral("%1/egtrain-%2-%3").arg(base, tag, name);
}

std::optional<StableRelease> parseLatestStableRelease(const QByteArray& json, QString* error) {
	QJsonParseError parseError;
	const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
	if (parseError.error != QJsonParseError::NoError) {
		setError(error, QStringLiteral("The release list from the EGTRAIN website is not valid JSON: %1").arg(parseError.errorString()));
		return std::nullopt;
	}

	if (!document.isArray()) {
		setError(error, QStringLiteral("The EGTRAIN website returned an invalid release list."));
		return std::nullopt;
	}
	const QJsonArray releases = document.array();
	if (releases.isEmpty()) {
		if (error && error->isEmpty())
			*error = QStringLiteral("The EGTRAIN website returned no releases.");
		return std::nullopt;
	}

	std::optional<StableRelease> latest;
	for (const auto& value : releases) {
		if (!value.isObject())
			continue;
		const QJsonObject object = value.toObject();
		if (!object.value(QStringLiteral("draft")).isBool()
			|| !object.value(QStringLiteral("prerelease")).isBool())
			continue;
		if (object.value(QStringLiteral("draft")).toBool()
			|| object.value(QStringLiteral("prerelease")).toBool())
			continue;
		const QString tag = object.value(QStringLiteral("tag_name")).toString();
		const std::optional<SemanticVersion> version = parseStableTag(tag.toStdString());
		if (!version || (latest && !((*latest).version < *version)))
			continue;

		// The release page is always the page of this version on the website, so html_url is not read.
		const QUrl releasePage(QStringLiteral("https://egtrain.samuelbruin.com/releases/%1/").arg(tag.mid(1)));

		QList<ReleaseAsset> assets;
		const QJsonValue rawAssets = object.value(QStringLiteral("assets"));
		if (rawAssets.isArray()) {
			for (const auto& rawAsset : rawAssets.toArray()) {
				if (!rawAsset.isObject())
					continue;
				const QJsonObject asset = rawAsset.toObject();
				const QString name = asset.value(QStringLiteral("name")).toString();
				if (name != updateManifestAssetName() && !isKnownPackageName(name, formatSemanticVersion(*version)))
					continue;
				const QUrl downloadUrl(asset.value(QStringLiteral("browser_download_url")).toString());
				if (isExpectedReleaseAssetUrl(tag, name, downloadUrl))
					assets.append({name, downloadUrl});
			}
		}
		latest = StableRelease{*version, tag, releaseNotes(object), releasePage, assets};
	}

	if (!latest)
		setError(error, QStringLiteral("The EGTRAIN website lists no stable release."));
	return latest;
}

std::optional<UpdateManifest> parseUpdateManifest(const QByteArray& json,
	const QString& expectedTag, const QString& distribution, QString* error) {
	QJsonParseError parseError;
	const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
	if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
		setManifestError(error, QStringLiteral("Invalid update manifest JSON."));
		return std::nullopt;
	}
	if (!parseStableTag(expectedTag.toStdString())) {
		setManifestError(error, QStringLiteral("Update manifest release tag is invalid."));
		return std::nullopt;
	}
	const QJsonObject root = document.object();
	const QString expectedVersion = expectedTag.mid(1);
	if (root.value(QStringLiteral("version")).toString() != expectedVersion
		|| !parseStableVersion(root.value(QStringLiteral("version")).toString().toStdString())) {
		setManifestError(error, QStringLiteral("Update manifest version does not match the release tag."));
		return std::nullopt;
	}
	const QJsonObject assets = root.value(QStringLiteral("assets")).toObject();
	const QJsonObject entry = assets.value(distribution).toObject();
	const QString asset = entry.value(QStringLiteral("name")).toString();
	const QString sha256 = entry.value(QStringLiteral("sha256")).toString();
	const double rawSize = entry.value(QStringLiteral("size")).toDouble(-1.0);
	if (!isUpdateAssetName(distribution, asset, expectedVersion)) {
		setManifestError(error, QStringLiteral("Update manifest has no valid package for this platform."));
		return std::nullopt;
	}
	static const QRegularExpression hashPattern(QStringLiteral("^[0-9a-f]{64}$"));
	if (!hashPattern.match(sha256).hasMatch()) {
		setManifestError(error, QStringLiteral("Update manifest has an invalid SHA-256."));
		return std::nullopt;
	}
	constexpr qint64 kMaxPackageBytes = 2LL * 1024 * 1024 * 1024;
	if (!std::isfinite(rawSize) || rawSize < 1.0 || rawSize > kMaxPackageBytes
		|| std::floor(rawSize) != rawSize) {
		setManifestError(error, QStringLiteral("Update manifest has an invalid package size."));
		return std::nullopt;
	}
	QStringList files;
	if (!parseManifestFiles(entry, &files)) {
		setManifestError(error, QStringLiteral("Update manifest has an invalid file list."));
		return std::nullopt;
	}
	return UpdateManifest{expectedVersion, distribution, asset, sha256, static_cast<qint64>(rawSize), files};
}

bool isUpdateAvailable(const SemanticVersion& current, const StableRelease& release) {
	return current < release.version;
}

QString formatSemanticVersion(const SemanticVersion& version) {
	return QStringLiteral("%1.%2.%3")
		.arg(version.major)
		.arg(version.minor)
		.arg(version.patch);
}
