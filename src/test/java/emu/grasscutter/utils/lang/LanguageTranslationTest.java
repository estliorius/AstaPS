package emu.grasscutter.utils.lang;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.utils.Utils;
import java.util.Locale;
import org.junit.jupiter.api.Test;

class LanguageTranslationTest {
    @Test
    void languageOnlyLocalesResolveToBundledFiles() {
        assertEquals("en-US", Utils.getLanguageCode(Locale.ENGLISH));
        assertEquals("zh-CN", Utils.getLanguageCode(Locale.CHINESE));
        assertEquals("zh-TW", Utils.getLanguageCode(Locale.forLanguageTag("zh-Hant")));
        assertEquals("zh-TW", Utils.getLanguageCode(Locale.TAIWAN));
        assertEquals("fr-FR", Utils.getLanguageCode(Locale.FRENCH));
        assertEquals("en-GB", Utils.getLanguageCode(Locale.UK));
        assertSame(Language.getLanguage("en-US"), Language.getLanguage("en"));
        assertSame(Language.getLanguage("zh-CN"), Language.getLanguage("zh_CN"));
    }

    @Test
    void argumentArraysRemainReusableAcrossRecipients() {
        var text = new Language.TextStrings("English");
        text.set("CHS", "中文");
        var args = new Object[] {text};
        var key = "commands.language.current_language";
        assertTrue(Language.translate(Locale.US, key, args).contains("English"));
        assertSame(text, args[0]);
        assertTrue(Language.translate(Locale.CHINA, key, args).contains("中文"));
        assertSame(text, args[0]);
        assertTrue(Language.translate(Locale.US, key, (Object) null).contains("null"));
    }
}
