/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <QCoreApplication>
#include <QHash>
#include <QLibraryInfo>
#include <QLocale>
#include <UI/Qt/GermanTranslator.h>

namespace Ladybird {

class FallbackTranslator final : public QTranslator {
public:
    explicit FallbackTranslator(QObject* parent)
        : QTranslator(parent)
    {
    }

    virtual bool isEmpty() const override { return false; }

    virtual QString translate(char const*, char const* source_text, char const*, int) const override
    {
        static QHash<QString, QString> const translations {
            // QLineEdit, QTextEdit and the like.
            { "&Undo", "&Rückgängig" },
            { "&Redo", "&Wiederholen" },
            { "Cu&t", "&Ausschneiden" },
            { "&Copy", "&Kopieren" },
            { "&Paste", "&Einfügen" },
            { "Delete", "Löschen" },
            { "Select All", "Alles auswählen" },
            { "Copy &Link Location", "&Linkadresse kopieren" },
            { "Insert Unicode control character", "Unicode-Steuerzeichen einfügen" },
            // QDialogButtonBox and QMessageBox.
            { "OK", "OK" },
            { "&OK", "&OK" },
            { "Cancel", "Abbrechen" },
            { "&Cancel", "&Abbrechen" },
            { "Close", "Schließen" },
            { "&Close", "&Schließen" },
            { "Apply", "Anwenden" },
            { "Reset", "Zurücksetzen" },
            { "Help", "Hilfe" },
            { "&Yes", "&Ja" },
            { "&No", "&Nein" },
            { "Yes to &All", "Ja für &alle" },
            { "N&o to All", "N&ein für alle" },
            { "Save", "Speichern" },
            { "&Save", "&Speichern" },
            { "Open", "Öffnen" },
            { "Discard", "Verwerfen" },
            { "Don't Save", "Nicht speichern" },
            { "Close without Saving", "Schließen ohne Speichern" },
            { "Retry", "Wiederholen" },
            { "Ignore", "Ignorieren" },
            { "Abort", "Abbrechen" },
            { "Restore Defaults", "Standard wiederherstellen" },
            { "Show Details...", "Details anzeigen …" },
            { "Hide Details...", "Details ausblenden …" },
            // QColorDialog.
            { "Select Color", "Farbe wählen" },
            { "&Basic colors", "&Grundfarben" },
            { "&Custom colors", "&Eigene Farben" },
            { "&Add to Custom Colors", "Zu eigenen Farben &hinzufügen" },
            { "&Pick Screen Color", "Farbe vom &Bildschirm wählen" },
            { "Hu&e:", "Farb&ton:" },
            { "&Sat:", "&Sättigung:" },
            { "&Val:", "&Hellwert:" },
            { "&Red:", "&Rot:" },
            { "&Green:", "&Grün:" },
            { "Bl&ue:", "Bla&u:" },
            { "A&lpha channel:", "A&lphakanal:" },
            { "&HTML:", "&HTML:" },
            // QFileDialog.
            { "Look in:", "Suchen in:" },
            { "File &name:", "Datei&name:" },
            { "Files of type:", "Dateityp:" },
            { "&Choose", "&Auswählen" },
            { "&Open", "Ö&ffnen" },
            { "Back", "Zurück" },
            { "Forward", "Vor" },
            { "Parent Directory", "Übergeordneter Ordner" },
            { "Create New Folder", "Neuen Ordner erstellen" },
            { "New Folder", "Neuer Ordner" },
            { "&New Folder", "&Neuer Ordner" },
            { "&Rename", "&Umbenennen" },
            { "&Delete", "&Löschen" },
            { "Show &hidden files", "&Versteckte Dateien anzeigen" },
            { "List View", "Listenansicht" },
            { "Detail View", "Detailansicht" },
            { "Name", "Name" },
            { "Size", "Größe" },
            { "Type", "Typ" },
            { "Date Modified", "Geändert" },
            { "All Files (*)", "Alle Dateien (*)" },
            { "Directory:", "Ordner:" },
            { "Recent Places", "Zuletzt besucht" },
            // QCalendarWidget, QDateTimeEdit, QKeySequenceEdit.
            { "Today", "Heute" },
            { "Clear", "Leeren" },
        };
        auto text = QString::fromUtf8(source_text);
        if (auto translation = translations.constFind(text); translation != translations.cend())
            return *translation;
        return {};
    }
};

void install_german_translations()
{
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));

    // NB: Qt asks the translator installed last first, so Qt's own one, where there is one, wins over the fallback.
    auto* application = QCoreApplication::instance();
    QCoreApplication::installTranslator(new FallbackTranslator(application));
    auto* qt_translator = new QTranslator(application);
    if (qt_translator->load(QLocale(QLocale::German), QStringLiteral("qtbase"), QStringLiteral("_"), QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        QCoreApplication::installTranslator(qt_translator);
    else
        delete qt_translator;
}

}
