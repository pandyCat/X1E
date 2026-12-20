package jp.sharpx1pocket.emulator;

import java.text.Normalizer;
import java.util.Locale;

final class SearchQuery {
    private final String[] words;

    SearchQuery(String text) { words = normalize(text).trim().split("\\s+"); }

    static String normalize(String text) {
        return Normalizer.normalize(text, Normalizer.Form.NFKC).toLowerCase(Locale.ROOT);
    }

    boolean matches(String label) {
        for (String word : words) {
            // A disk suffix such as B must match separately from the B in Nobunaga.
            if (words.length > 1 && word.length() == 1 && isAsciiAlphanumeric(word.charAt(0))) {
                if (!containsStandalone(label, word.charAt(0))) return false;
            } else if (!label.contains(word)) {
                return false;
            }
        }
        return true;
    }

    private static boolean containsStandalone(String label, char letter) {
        for (int i = label.indexOf(letter); i >= 0; i = label.indexOf(letter, i + 1)) {
            boolean startsWord = i == 0 || !isAsciiAlphanumeric(label.charAt(i - 1));
            boolean endsWord = i + 1 == label.length() || !isAsciiAlphanumeric(label.charAt(i + 1));
            if (startsWord && endsWord) return true;
        }
        return false;
    }

    private static boolean isAsciiAlphanumeric(char value) {
        return (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9');
    }
}
