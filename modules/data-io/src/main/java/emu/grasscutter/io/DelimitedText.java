package emu.grasscutter.io;

import java.util.ArrayList;
import java.util.List;

public final class DelimitedText {
    private DelimitedText() {}

    /** Preserve empty leading and internal cells. Omit the empty cell after a final separator. */
    public static List<String> split(String input, int separator) {
        var output = new ArrayList<String>();
        int start = 0;
        for (int next = input.indexOf(separator);
                next >= 0;
                next = input.indexOf(separator, start)) {
            output.add(input.substring(start, next));
            start = next + Character.charCount(separator);
        }
        if (start < input.length()) output.add(input.substring(start));
        return output;
    }
}
