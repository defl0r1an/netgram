// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/translator/implementations/base.h"

#include <QtNetwork/QNetworkAccessManager>

namespace Ayu::Translator {

class MicrosoftTranslator final : public MultiThreadTranslator {
public:
	static MicrosoftTranslator &instance();
	[[nodiscard]] static bool configured();
	[[nodiscard]] static QString region();
	[[nodiscard]] static bool configure(QString key, QString location);
	[[nodiscard]] static bool forget();

	[[nodiscard]] int getMaxRetries() const override { return 1; }
	[[nodiscard]] QPointer<QNetworkReply> startSingleTranslation(
		const MultiThreadArgs &args) override;

private:
	MicrosoftTranslator() = default;
	QNetworkAccessManager _nam;
};

} // namespace Ayu::Translator
