package emu.grasscutter.utils;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.Grasscutter;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.ValueSource;

class StartupArgumentsTest {
    @ParameterizedTest
    @ValueSource(strings = {"-dump", "-dump=", "-dump=items,", "-dump=,en", "-dump=items,en,extra"})
    void invalidDumpSyntaxStopsStartupWithoutThrowing(String argument) {
        assertTrue(StartupArguments.parse(new String[] {argument}));
    }

    @Test
    void preservesEmptyValuesAndEmbeddedEqualsSigns() {
        var previous = Grasscutter.getPreferredLanguage();
        try {
            assertFalse(StartupArguments.parse(new String[] {"-lang="}));
            assertEquals("", Grasscutter.getPreferredLanguage());
            assertFalse(StartupArguments.parse(new String[] {"-LANG=a=b"}));
            assertEquals("a=b", Grasscutter.getPreferredLanguage());
        } finally {
            Grasscutter.setPreferredLanguage(previous);
        }
    }
}
