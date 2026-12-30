package emu.grasscutter.config;

import java.net.URI;

/** Shape checks only. Do not look up DNS records, construct clients or report URI contents. */
final class EndpointSyntax {
    private EndpointSyntax() {}

    static boolean webSocket(String url) {
        try {
            var uri = URI.create(url);
            return ("ws".equalsIgnoreCase(uri.getScheme())
                            || "wss".equalsIgnoreCase(uri.getScheme()))
                    && uri.getHost() != null
                    && uri.getRawFragment() == null
                    && !uri.getRawAuthority().endsWith(":")
                    && validPort(uri.getPort());
        } catch (IllegalArgumentException malformed) {
            return false;
        }
    }

    static boolean mongo(String uri) {
        boolean srv = uri.startsWith("mongodb+srv://");
        if (!srv && !uri.startsWith("mongodb://")) return false;
        var authority = uri.substring(uri.indexOf("://") + 3).split("[/?#]", 2)[0];
        int credentials = authority.indexOf('@');
        if (credentials != authority.lastIndexOf('@')) return false;
        // Split after userinfo. A comma can occur in a password, and encoded socket paths
        // and local service names need not be valid DNS names.
        var hosts = authority.substring(credentials + 1).split(",", -1);
        if (srv && hosts.length != 1) return false;
        for (var endpoint : hosts) {
            if (!mongoHost(endpoint, srv)) return false;
        }
        return true;
    }

    private static boolean mongoHost(String endpoint, boolean srv) {
        if (endpoint.isEmpty()
                || endpoint.endsWith(":")
                || endpoint.indexOf('\\') >= 0
                || endpoint.codePoints()
                        .anyMatch(c -> Character.isWhitespace(c) || Character.isISOControl(c)))
            return false;
        if (endpoint.startsWith("[")) {
            // Let the JDK parse a single bracketed IPv6 literal and its optional port.
            if (srv) return false;
            try {
                var uri = URI.create("mongodb://" + endpoint);
                return uri.getHost() != null && validPort(uri.getPort());
            } catch (IllegalArgumentException malformed) {
                return false;
            }
        }
        if (endpoint.contains("[") || endpoint.contains("]")) return false;
        int colon = endpoint.indexOf(':');
        if (colon == -1) return true;
        if (srv || colon == 0 || colon != endpoint.lastIndexOf(':')) return false;
        var port = endpoint.substring(colon + 1);
        if (!port.chars().allMatch(c -> c >= '0' && c <= '9')) return false;
        try {
            return validPort(Integer.parseInt(port));
        } catch (NumberFormatException overflow) {
            return false;
        }
    }

    private static boolean validPort(int port) {
        return port == -1 || (port > 0 && port <= 65535);
    }
}
