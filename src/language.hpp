#pragma once

#include <QJsonObject>
#include <QTranslator>

namespace pasiu {

QString text(const char *english);

class PolishCatalog final : public QTranslator
{
public:
    PolishCatalog();
    QString translate(const char *context, const char *source, const char *disambiguation, int count) const override;
    bool isEmpty() const override { return entries_.isEmpty(); }

private:
    QJsonObject entries_;
};

class Language
{
public:
    explicit Language(bool polish);
    void setPolish(bool polish);
    bool isPolish() const { return polish_; }

private:
    QTranslator qtBase_;
    PolishCatalog catalog_;
    bool polish_ = false;
};

} // namespace pasiu
