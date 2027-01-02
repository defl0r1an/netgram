// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/translator/implementations/microsoft.h"

#include "ayu/features/translator/html_parser.h"
#include "settings.h"

#include <string>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkRequest>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#endif

namespace Ayu::Translator {
namespace {

struct Credentials {
	QByteArray key;
	QByteArray region;
};

#ifdef Q_OS_WIN

[[nodiscard]] std::wstring CredentialName() {
	const auto path = QDir(cWorkingDir()).absolutePath().toCaseFolded();
	const auto id = QCryptographicHash::hash(
		path.toUtf8(),
		QCryptographicHash::Sha256).toHex();
	return (u"netgram/AzureTranslator/"_q + QString::fromLatin1(id)).toStdWString();
}

[[nodiscard]] bool ValidCredentials(const Credentials &data) {
	static const auto region = QRegularExpression(
		u"\\A[a-z0-9-]{0,64}\\z"_q);
	if (data.key.isEmpty()
		|| data.key.size() > 512
		|| !region.match(QString::fromLatin1(data.region)).hasMatch()) {
		return false;
	}
	for (const auto c : data.key) {
		if (c <= ' ' || c >= 127) {
			return false;
		}
	}
	return true;
}

#endif

[[nodiscard]] Credentials ReadCredentials() {
#ifdef Q_OS_WIN
	PCREDENTIALW entry = nullptr;
	if (!CredReadW(CredentialName().c_str(), CRED_TYPE_GENERIC, 0, &entry)) {
		return {};
	}
	const auto cleanup = gsl::finally([&] {
		if (entry->CredentialBlob) {
			SecureZeroMemory(entry->CredentialBlob, entry->CredentialBlobSize);
		}
		CredFree(entry);
	});
	if (!entry->CredentialBlob || entry->CredentialBlobSize > 512) {
		return {};
	}
	auto result = Credentials{
		.key = QByteArray(
			reinterpret_cast<const char*>(entry->CredentialBlob),
			int(entry->CredentialBlobSize)),
		.region = entry->UserName
			? QString::fromWCharArray(entry->UserName).toLatin1()
			: QByteArray(),
	};
	if (result.region == "global") {
		result.region.clear();
	}
	if (ValidCredentials(result)) {
		return result;
	}
#endif
	return {};
}

[[nodiscard]] QString LanguageCode(QString code) {
	code = code.trimmed().replace(u'_', u'-');
	if (code.compare(u"zh"_q, Qt::CaseInsensitive) == 0
		|| code.compare(u"zh-CN"_q, Qt::CaseInsensitive) == 0) {
		return u"zh-Hans"_q;
	} else if (code.compare(u"zh-TW"_q, Qt::CaseInsensitive) == 0) {
		return u"zh-Hant"_q;
	}
	return code;
}

[[nodiscard]] QString ParseResponse(const QByteArray &body) {
	const auto root = QJsonDocument::fromJson(body).array();
	if (root.size() != 1) {
		return {};
	}
	const auto translations = root.at(0).toObject().value(
		u"translations"_q).toArray();
	return (translations.size() == 1)
		? translations.at(0).toObject().value(u"text"_q).toString()
		: QString();
}

} // namespace

bool MicrosoftTranslator::configured() {
	return !ReadCredentials().key.isEmpty();
}

QString MicrosoftTranslator::region() {
	return QString::fromLatin1(ReadCredentials().region);
}

bool MicrosoftTranslator::configure(QString key, QString location) {
#ifdef Q_OS_WIN
	auto target = CredentialName();
	auto data = Credentials{
		.key = key.trimmed().toUtf8(),
		.region = location.trimmed().toLower().toUtf8(),
	};
	if (!ValidCredentials(data)) {
		return false;
	}
	auto region = data.region.isEmpty()
		? std::wstring(L"global")
		: QString::fromLatin1(data.region).toStdWString();
	auto entry = CREDENTIALW{};
	entry.Type = CRED_TYPE_GENERIC;
	entry.TargetName = target.data();
	entry.UserName = region.data();
	entry.CredentialBlobSize = DWORD(data.key.size());
	entry.CredentialBlob = reinterpret_cast<LPBYTE>(data.key.data());
	entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
	const auto saved = CredWriteW(&entry, 0);
	SecureZeroMemory(data.key.data(), data.key.size());
	return saved != FALSE;
#else
	return false;
#endif
}

bool MicrosoftTranslator::forget() {
#ifdef Q_OS_WIN
	return CredDeleteW(CredentialName().c_str(), CRED_TYPE_GENERIC, 0)
		|| (GetLastError() == ERROR_NOT_FOUND);
#else
	return false;
#endif
}

MicrosoftTranslator &MicrosoftTranslator::instance() {
	static MicrosoftTranslator translator;
	return translator;
}

QPointer<QNetworkReply> MicrosoftTranslator::startSingleTranslation(
		const MultiThreadArgs &args) {
	const auto &text = args.parsedData.text.text;
	const auto to = LanguageCode(args.parsedData.toLang);
	const auto credentials = ReadCredentials();
	if (text.isEmpty() || text.size() > 50000 || to.isEmpty() || credentials.key.isEmpty()) {
		if (args.onFail) {
			args.onFail();
		}
		return nullptr;
	}

	auto url = QUrl(u"https://api.cognitive.microsofttranslator.com/translate"_q);
	auto query = QUrlQuery();
	query.addQueryItem(u"api-version"_q, u"3.0"_q);
	query.addQueryItem(u"to"_q, to);
	const auto from = LanguageCode(args.parsedData.fromLang);
	if (!from.isEmpty() && from.compare(u"auto"_q, Qt::CaseInsensitive)) {
		query.addQueryItem(u"from"_q, from);
	}
	url.setQuery(query);
	auto request = QNetworkRequest(url);
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::ManualRedirectPolicy);
	request.setTransferTimeout(15000);
	request.setRawHeader("Ocp-Apim-Subscription-Key", credentials.key);
	if (!credentials.region.isEmpty()) {
		request.setRawHeader("Ocp-Apim-Subscription-Region", credentials.region);
	}
	request.setHeader(
		QNetworkRequest::ContentTypeHeader,
		u"application/json; charset=UTF-8"_q);
	const auto body = QJsonDocument(QJsonArray{
		QJsonObject{ { u"Text"_q, text } },
	}).toJson(QJsonDocument::Compact);
	const auto reply = _nam.post(request, body);
	QObject::connect(reply, &QNetworkReply::finished, reply,
		[reply, success = args.onSuccess, fail = args.onFail] {
			reply->deleteLater();
			const auto result = (reply->error() == QNetworkReply::NoError
				&& reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200)
				? ParseResponse(reply->readAll())
				: QString();
			if (result.trimmed().isEmpty()) {
				if (fail) {
					fail();
				}
			} else if (success) {
				success(Html::htmlToEntities(result));
			}
		});
	return QPointer<QNetworkReply>(reply);
}

} // namespace Ayu::Translator
