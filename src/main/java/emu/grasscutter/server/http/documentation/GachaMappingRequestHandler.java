package emu.grasscutter.server.http.documentation;

import static emu.grasscutter.config.Configuration.DOCUMENT_LANGUAGE;

import emu.grasscutter.data.ResourceLoader;
import emu.grasscutter.tools.Tools;
import emu.grasscutter.utils.lang.Language;
import io.javalin.http.*;
import java.util.Objects;
import java.util.function.Supplier;

final class GachaMappingRequestHandler implements DocumentationHandler {
    private final Supplier<String> generator;
    private String cached;

    GachaMappingRequestHandler() {
        this(() -> {
            // On a cache hit the language lookup alone will not populate game data. Wait
            // for the tables even when HTTP has been configured to start before the game.
            ResourceLoader.loadAll();
            int language = Language.TextStrings.MAP_LANGUAGES.getOrDefault(DOCUMENT_LANGUAGE, 0);
            return Tools.createGachaMappingJsons().get(language);
        });
    }

    GachaMappingRequestHandler(Supplier<String> generator) {
        this.generator = generator;
    }

    // Registering this route on a dispatch-only server must not load the entire game.
    // Keep only the configured language and let a failed request retry on the next call.
    synchronized String mapping() {
        if (cached == null) cached = Objects.requireNonNull(generator.get());
        return cached;
    }

    @Override
    public void handle(Context ctx) {
        ctx.contentType(ContentType.APPLICATION_JSON).result(mapping());
    }
}
