import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.KeyStore;
import java.util.Base64;

/**
 * The two files apksigner signs with, out of a PKCS12 keystore: the private key as unencrypted PKCS#8 DER and its certificate as PEM.
 * tools/export/android_signing.py runs it from source; the password comes through the environment and nothing of the key is printed.
 *
 *     java ExportKey.java <keystore> <alias> <password variable> <key file> <certificate file>
 */
public class ExportKey {
    public static void main(String[] arguments) throws Exception {
        char[] password = System.getenv(arguments[2]).toCharArray();
        KeyStore store = KeyStore.getInstance("PKCS12");
        try (InputStream input = Files.newInputStream(Path.of(arguments[0]))) {
            store.load(input, password);
        }
        Files.write(Path.of(arguments[3]), store.getKey(arguments[1], password).getEncoded());
        String body = Base64.getMimeEncoder(64, new byte[] {'\n'}).encodeToString(store.getCertificate(arguments[1]).getEncoded());
        Files.writeString(Path.of(arguments[4]), "-----BEGIN CERTIFICATE-----\n" + body + "\n-----END CERTIFICATE-----\n",
                          StandardCharsets.US_ASCII);
    }
}
