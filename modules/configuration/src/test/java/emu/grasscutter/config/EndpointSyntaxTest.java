package emu.grasscutter.config;

import static org.junit.jupiter.api.Assertions.*;

import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.ValueSource;

class EndpointSyntaxTest {
    @ParameterizedTest
    @ValueSource(
            strings = {
                "mongodb://mongodb-run:27017",
                "mongodb://mongo_service/",
                "mongodb://local:1,localhost:65535,[::1]:27017/db?replicaSet=rs0",
                "mongodb://username:p%40ss,word@host:27017",
                "mongodb://%2Ftmp%2Fmongodb-27017.sock",
                "mongodb+srv://example.invalid/db?retryWrites=true"
            })
    void acceptsSeedListsAndLocalDeployments(String uri) {
        assertTrue(EndpointSyntax.mongo(uri));
    }

    @ParameterizedTest
    @ValueSource(
            strings = {
                "mongodb://host:70000",
                "mongodb://host:0",
                "mongodb://host:",
                "mongodb://host:-1",
                "mongodb://host:2147483648",
                "mongodb://host:abc",
                "mongodb://host:27017,second:70000",
                "mongodb://host,,second",
                "mongodb://host,",
                "mongodb://[::1]:65536/",
                "mongodb://[::1",
                "mongodb://::1:27017",
                "mongodb://:27017",
                "mongodb://host with spaces",
                "mongodb+srv://host:27017",
                "mongodb+srv://one,two"
            })
    void rejectsMalformedSeedsAndPorts(String uri) {
        assertFalse(EndpointSyntax.mongo(uri));
    }

    @ParameterizedTest
    @ValueSource(strings = {"ws://127.0.0.1:1111", "wss://[::1]/path?key=value", "ws://astaps-run"})
    void acceptsWebSocketAddresses(String uri) {
        assertTrue(EndpointSyntax.webSocket(uri));
    }

    @ParameterizedTest
    @ValueSource(
            strings = {
                "ws://:1111",
                "ws://localhost:0",
                "wss://localhost:70000",
                "ws://host:x",
                "ws://host:",
                "ws://bad host/",
                "ws://host/#fragment",
                "http://host"
            })
    void rejectsInvalidWebSocketAddresses(String uri) {
        assertFalse(EndpointSyntax.webSocket(uri));
    }
}
