// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string_view>

namespace coretx::web {
[[nodiscard]] constexpr const char* translate(const char* de, const char* en) noexcept {
#if defined(CORETX_LANGUAGE_DE)
    (void)en;
    return de;
#else
    (void)de;
    return en;
#endif
}

// Some low-level editor errors are language-independent firmware diagnostics.
[[nodiscard]] inline const char* localize_error(const char* message) noexcept {
#if defined(CORETX_LANGUAGE_DE)
    if (!message) {
        return nullptr;
    }
    constexpr const char* messages[][2]{
        {"TANK READ ONLY", "Kettenmischer-Zeilen sind schreibgeschuetzt."},
        {"TANK CHANNEL", "Kanal ist durch den Kettenmischer belegt."},
        {"LIST FULL", "Liste ist voll."},
        {"NO LINE", "Keine Zeile vorhanden."},
        {"NO FREE CHANNEL", "Kein freier Kanal verfuegbar."},
        {"CANNOT INSERT", "Zeile konnte nicht eingefuegt werden."},
        {"CANNOT DELETE", "Zeile konnte nicht geloescht werden."},
        {"FIRST IN TARGET", "Bereits erste Zeile dieses Ziels."},
        {"LAST IN TARGET", "Bereits letzte Zeile dieses Ziels."},
        {"VALUE OUT OF RANGE", "Wert liegt ausserhalb des erlaubten Bereichs."},
        {"READ ONLY", "Schreibgeschuetzt."},
        {"too many input or mixer lines", "Zu viele Eingangs- oder Mischerzeilen."},
        {"destination index out of range", "Zielindex liegt ausserhalb des erlaubten Bereichs."},
        {"lines must be grouped in ascending destination order",
         "Zeilen muessen aufsteigend nach ihrem Ziel gruppiert bleiben."},
        {"invalid or unsupported source", "Ungueltige oder nicht unterstuetzte Quelle."},
        {"invalid switch condition", "Ungueltige Schaltbedingung."},
        {"invalid input settings", "Ungueltige Eingangseinstellungen."},
        {"invalid mixer settings", "Ungueltige Mischereinstellungen."},
        {"invalid output settings", "Ungueltige Ausgangseinstellungen."},
        {"control value out of range", "Geberwert liegt ausserhalb des erlaubten Bereichs."},
        {"mixer accumulator overflow", "Mischer-Akkumulator uebergelaufen."},
        {"invalid virtual switch", "Ungueltiger virtueller Schalter."},
        {"virtual switch cycle", "Zyklus in den virtuellen Schaltern."},
        {"invalid dashboard channel", "Ungueltiger Dashboard-Kanal."},
        {"invalid MultiSwitch page", "Ungueltige MultiSwitch-Seite."},
        {"duplicate MultiSwitch target", "MultiSwitch-Ziel ist mehrfach belegt."},
        {"invalid curve points", "Ungueltige Kurvenpunkte."},
        {"invalid tank mixer settings or managed lines",
         "Ungueltige Kettenmischer-Einstellungen oder Modulzeilen."},
        {"tank channel contains manual mixer lines",
         "Kettenmischer-Kanal durch manuellen Mischer belegt."},
        {"not enough mixer line capacity", "Nicht genug Platz fuer Mischerzeilen."},
        {"no unused default model curve", "Keine unbenutzte Standardkurve verfuegbar."},
        {"tank mixer module not compiled in", "Kettenmischer-Modul ist nicht verfuegbar."},
        {"unknown error", "Unbekannter Fehler."},
    };
    for (const auto& entry : messages) {
        if (std::string_view{message} == entry[0]) {
            return entry[1];
        }
    }
#endif
    return message;
}
} // namespace coretx::web
