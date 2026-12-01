# NA — fase 2: cara de Minecraft Java

## O que mudou

### Menus (estilo do jogo, usando as imagens do seu client.jar)
- **Menu principal**: Singleplayer, Multiplayer (desativado), Options..., Trocar client.jar, Quit Game.
  Frase amarela pulsando ao lado do logo (`texts/splashes.txt` do jar).
- **Options**: sliders no estilo do jogo — Render Distance (2–10 chunks), FOV (30–110), Sensitivity.
  Valem na hora e ficam guardados. Abre do menu principal e do menu de pausa.
- **Pausa**: Back to Game / Options... / Save and Quit to Title.
- **Tela de morte**: "You died!" com Respawn e Title Screen.

### Jogador
- **Vida**: 10 corações (20 meios-corações) acima da hotbar, com os ícones do `gui/icons.png`
  (jars novos sem esse arquivo usam corações desenhados por código).
- **Dano de queda**: cada bloco acima de 3 tira meio coração.
- **Regeneração**: meio coração a cada 4 s.
- **Afogamento**: 15 s de ar (bolhas aparecem na direita); depois 1 coração por segundo.
- Flash vermelho ao levar dano; tom azul debaixo de água.
- Vida e posição são guardadas em `<mundo>.player` ao lado do `.world`.

### Água
- Novo bloco `WATER` (id 9). Mares e lagos até o nível 24 (`SEA_LEVEL`).
- Translúcida, com a superfície um pouco abaixo do topo; a textura vem de `water_still` do jar.
- Nadar como no 1.7.10: segurar Saltar sobe, afunda devagar, impulso para sair na margem.
- Cair na água não causa dano. Dá para colocar bloco de água (está no inventário) e o raio de
  quebrar/colocar atravessa a água.
- Debaixo de água a névoa fica azul e curta.

## Arquivos
| Arquivo | Mudança |
|---|---|
| `game/World.*` | `WATER`, `SEA_LEVEL`, malha da água separada, água não é sólida |
| `game/Player.hpp` | vida, ar, queda, nadar, afogar, regenerar |
| `native-lib.cpp` | passe de água translúcida, opções em tempo real, status para a UI, respawn |
| `NativeLib.kt` | `nativeSetSettings`, `nativeGetStatus`, `nativeRespawn`, `nativeSetHealth` |
| `Settings.kt` (novo) | opções guardadas em SharedPreferences |
| `McUi.kt` | `McSlider`, `SplashView`, `McText` com tamanho em dobro, tema com `icons`/`splash` |
| `HudViews.kt` | `HeartsView`, `FxView`, água na paleta de itens |
| `AtlasBuilder.kt` | tile 10 = água (pinta de azul só em jars 1.13+) |
| `MainActivity.kt` | menus, opções, pausa, morte, salvar jogador |

## Testes (no PC)
```bash
cd app/src/main/cpp
g++ -std=c++17 -O2 -I. -o test_save tests/test_save.cpp game/World.cpp && ./test_save
g++ -std=c++17 -O2 -I. -o test_gameplay tests/test_gameplay.cpp game/World.cpp && ./test_gameplay
```
Ambos devem terminar com `PASSARAM (0 falhas)`.

## Limitações conhecidas
- O save grava todos os chunks já gerados (nunca descarrega). Com Render Distance alta e muito
  passeio o arquivo cresce (cada chunk ~16 KB; limite de leitura: 20000 chunks).
- Mundos criados antes desta versão não têm água (o terreno já estava gerado).
- A água é só de fonte (sem fluxo) e o fundo do mar é de areia.


## Estrutura atual (motor de blocos como app principal)
- App: `com.mynative.na` (MainActivity abre o menu; qualquer .jar/.zip escolhido pelo seletor de arquivos; sem texturas do Minecraft, o motor usa texturas geradas).
- Nativo: `libmyapplication.so` = `native-lib.cpp` + `game/World.cpp` (CMake em `app/src/main/cpp`).
- Texturas: `AtlasBuilder.kt` / `JarAssets.kt` leem o client.jar e mandam o atlas para `nativeInit`.
- `cpp/net/` e `cpp/tools/main_cli.cpp` (cliente de rede de teste) nao entram no APK.
- O launcher de JVM/LWJGL (libnacore, libnalauncher, libglfw, libopenal, libunpack200) foi removido.

## mini-JVM — rodada java.io (29/11/2026)
- Novo `minijvm/io.inc` (incluído em minijvm.cpp): java.io completo (ByteArray/File/Data/Buffered/Pushback/
  InputStreamReader/BufferedReader/LineNumberReader/GZIP+Inflater input; ByteArrayOutputStream, StringWriter,
  File/Data/Buffered/PrintStream/PrintWriter/BufferedWriter/OutputStreamWriter), StringTokenizer,
  AtomicInteger/Long/Boolean/Reference, Class/ClassLoader.getResourceAsStream, Properties.load/store,
  System.setOut/setErr/in. Novas exceções: EOFException, ZipException, UTFDataFormatException.
- Método do JDK faltante chamado 1000x vira erro claro ("chamado em laço") em vez de gastar o limite de 4000.
- (rodada 2) Class.isAnonymousClass/isLocalClass/isMemberClass/getEnclosingClass/getDeclaringClass, ThreadLocal
  (get/set/remove, initialValue), Arrays.hashCode/deepHashCode. O log "[faltando]" de método virtual agora
  mostra o objeto receptor: "[objeto: classe nk=N]".
- (rodada 3) Objeto "cru" de interface do JDK (ex.: java/util/Map criado por reflexão do Gson) agora vira a
  implementação (HashMap/ArrayList/HashSet/TreeMap...) em Class.newInstance, Constructor.newInstance e ao
  chamar qualquer método nele.
- (rodada 4) Integer/Long/Short: highestOneBit, lowestOneBit, reverse, reverseBytes, rotateLeft/Right, toOctalString,
  compareUnsigned, divideUnsigned, remainderUnsigned, toUnsignedLong/String.
  "[batimento]": a cada 5 s de execução o log mostra a pilha atual (para achar travamento/laço infinito).

## LWJGL (GLFW) — janela, entrada e GL (glfw.inc)
- Descoberto no log: o lwjgl.jar em uso é o do MojoLauncher (lwjgl2-glfw): `GLFWDisplay` + `liblwjgl64.so`.
  O nativo e o Java compartilham ByteBuffers diretos (eventos: mouse 22 bytes, teclado 18 bytes).
- `glfw.inc` implementa os natives de GLFWDisplay, GLFWContextImplementation, GLFWPeerInfo e GLContext, o protocolo
  de eventos, o mapa de teclas GLFW -> LWJGL e um despachante GENÉRICO das ~900 funções GL (`nglXxx`): o último
  argumento long é o ponteiro da função (arm64/x86-64; não vale para armeabi-v7a).
- Janela/GL/entrada vêm de uma interface `NalHost` (minijvm.hpp). Padrão = host sem tela (testes). O host do Android
  (EGL + SurfaceView + gl4es) AINDA NÃO existe: `minijvm_set_host()` é o ponto de encaixe.
- `lwjglHook()`: métodos Java do LWJGL trocados por C++ (hoje `MemoryUtil.encode`, que precisaria de CharsetEncoder).
- Classes `sun/` e `jdk/` agora são stubs do JDK (o MemoryUtil cai sozinho no plano B JNI).
- Teste no PC com as classes reais do LWJGL: `tests/lwjgl/run_lwjgl_test.sh` (precisa de lwjgl.jar e lwjgl_util.jar).

## mini-JVM — rodada imagens (30/11/2026)
- Novo `minijvm/img.inc` (incluído em minijvm.cpp): decodificador de PNG em C++ (todos os tipos de cor, 1–16 bits,
  entrelaçado Adam7, tRNS, os 5 filtros) e gravador de PNG; `javax.imageio.ImageIO.read(InputStream|File)` e
  `ImageIO.write(img,"png",OutputStream|File)`; `java.awt.image.BufferedImage` (construtor, getWidth/getHeight/getType,
  getRGB/setRGB simples e em bloco, getSubimage); `Graphics2D` mínimo (getGraphics/createGraphics, drawImage com
  alpha e escala, dispose). Pixels ficam em `mem` (ARGB int32 LE); cap=largura, lim=altura, mode=tipo, big=tem alpha.
- PNG cinza de 8/16 bits recebe a curva sRGB no decode (o Java trata como "cinza linear" e o getRGB converte); 16 bits
  arredonda como o Java. Testado contra o Java real: `tests TestImg` (15 PNGs em `pngtest/`, gerados com PIL + um
  escritor manual p/ Adam7 e 16 bits) — resultado idêntico.
- Novas exceções: IIOException, RasterFormatException.
- Faltam: JPEG, Graphics2D.setColor/fillRect/drawString, BufferedImage.getRaster/getColorModel.

## mini-JVM — rodada data/hora (30/11/2026)
- Novo `minijvm/time.inc` (incluído em minijvm.cpp): `java.util.Date`, `Calendar`/`GregorianCalendar`, `TimeZone`,
  `java.text.SimpleDateFormat` (format + parse) e `DateFormat.getDateInstance/getTimeInstance/getDateTimeInstance`.
  Também `java.sql.Timestamp/Date` (como Date) e `ParseException`. `Class.getSigners()` devolve null.
- Calendar: `set()` adiado como no Java (resolução por grupo de campos: DATE / DAY_OF_YEAR / WEEK_OF_MONTH+DOW /
  DAY_OF_WEEK_IN_MONTH+DOW / WEEK_OF_YEAR+DOW), `add`, `roll`, `clear`, `getActualMaximum`, semanas com
  `setFirstDayOfWeek`/`setMinimalDaysInFirstWeek`, `setTimeZone`, `getDisplayName`, `compareTo/before/after/equals/clone`.
- Fusos: UTC/GMT/GMT±hh:mm fixos; nomes (America/Sao_Paulo...) usam a tzdata do sistema (setenv TZ + localtime_r).
  ID desconhecido vira GMT como no Java. Fuso padrão: TZ, propriedade persist.sys.timezone (Android), /etc/timezone.
  Horário de verão: lacuna empurra para frente, sobreposição usa o horário padrão (igual ao Java).
- Testado contra o Java real (`tests TestTime`, 198 linhas) em UTC, São Paulo, Nova York, Kolkata, Tóquio, Sydney, Manaus.
  Diferença conhecida: Europe/London em 1970 (tzdata diz BST, o Java diz GMT).
- Limites: calendário gregoriano puro (o Java usa o juliano antes de 1582); só inglês; sem java.time; `z` mostra a
  sigla da tzdata (para fusos que a tzdata dá em número há uma tabela com BRT/AMT/ART/COT/PET/CLT/MSK etc.).

## Carregar o Minecraft de uma pasta .minecraft (somente leitura) — 30/11/2026
- Menu: **"Carregar Minecraft (.minecraft)"** (nos dois menus). Escolha a pasta .minecraft no seletor do sistema, depois a versão
  (as pastas `versions/<id>/<id>.json`). **Nada é copiado**: a mini-JVM lê `versions/`, `libraries/` e `assets/` direto do lugar.
  O jogo escreve só na pasta privada do app (`files/game/mc`: options, logs, mundos); a sua .minecraft não é alterada.
- Permissão: a JVM acessa a pasta por caminho (fopen), então o app pede "acesso a todos os arquivos" (Android 11+,
  `MANAGE_EXTERNAL_STORAGE`) ou leitura (até o Android 10). O app guia: toque em Permitir e ligue a opção.
- Só funcionam pastas do armazenamento interno ou do cartão SD (o seletor devolve `primary:` ou `XXXX-XXXX:`). Pastas dentro de
  `Android/data/<outro app>` (ex.: a .minecraft do PojavLauncher) o Android 11+ NÃO deixa ler: nesse caso copie para outra pasta.
- Estado em `files/game/mc.cfg` (`dir=` / `version=`); `McFolder.kt` (novo) cuida disso. A JVM roda em outro processo (:jar), por isso arquivo.
- C++ — `minijvm/mcdir.inc` (novo): lê o JSON da versão (formato antigo `name`+`natives`+`minecraftArguments` e o novo
  `downloads.artifact.path`+`arguments.game`; regras de SO com "linux"; `inheritsFrom` para versões-filhas) e monta: jar do cliente,
  classpath na ordem do JSON, classe principal, índice de assets e os argumentos (`--assetsDir <.minecraft>/assets`, `--assetIndex`, ...).
  LWJGL padrão (2.x e 3.x) e jars de natives ficam de fora: vale o `lwjgl.jar` alterado (GLFW) de `files/libs`, que entra primeiro.
  Libs que o JSON cita e não existem em disco aparecem no log: `[mc] lib ausente: ...`. Sem `mc.cfg` tudo funciona como antes.
- "Ver último log da JVM" agora só mostra o log (antes rodava o jar de novo). O teste Hello roda numa pasta sem mc.cfg.
- Testes no PC: `tests/mcdir/make_fixture.py <pasta>` cria uma .minecraft falsa (1.7.10 antigo, 1.12.2 novo, filho, quebrada);
  `g++ -std=c++17 -I. -o test_mcdir tests/mcdir/test_mcdir.cpp && ./test_mcdir <pasta>` -> `PASSARAM (0 falhas)`.
- NÃO testado no aparelho (nem compilado em Kotlin aqui): o seletor de pasta, a tela de permissão e a leitura real de /storage.

## Rodada: host de tela do Android (EGL + SurfaceView + gl4es)
- `cpp/android_host.cpp` (novo, entra em libnajvm.so): implementa `NalHost` e se registra com `minijvm_set_host`.
  EGL do sistema (GLES 2, RGBA8 + profundidade 24/stencil 8; cai para profundidade 16) criado na thread da mini-JVM.
  `glProc(nome)` devolve a função do **gl4es** (`libgl4es_114.so`, em `app/src/main/jniLibs/arm64-v8a/`), que traduz o OpenGL 2.1 do 1.7.10 para GLES 2.
  Env do gl4es: `LIBGL_ES=2`, `LIBGL_GL=21`, `LIBGL_NOBANNER=1`; `set_getprocaddress(eglGetProcAddress)` e `set_getmainfbsize`.
  (O `eglXxx` exportado pelo gl4es é só repasse para o EGL do sistema — verificado no disassembly — por isso não é usado.)
- Log novo: `[tela] gl4es carregado`, `[tela] GL (gl4es): versão=... renderizador=...`, `[tela] primeiro quadro apresentado`, e `[tela] EGL: ... falhou (0x...)` se algo der errado.
- `JarRunActivity`: agora tem uma SurfaceView (resolução interna fixa: 480 de altura, largura pelo aspecto da tela) com o painel de log por cima.
  O log some sozinho no primeiro quadro; botão "Log" (canto inferior direito) traz de volta; ao jogo terminar o log reaparece. Tela cheia, tela não apaga, paisagem.
- Entrada (v1, sem controles na tela): 1 dedo = mouse (encostar = botão esquerdo, arrastar = olhar/mover cursor; com o cursor preso o dedo move só o delta),
  2º dedo = botão direito; Voltar = ESC; teclado físico (letras, números, setas, Enter, Tab, Shift/Ctrl/Alt, F1–F12). Teclado virtual: ainda não.
- JNI novos em `JvmRunner`: `nativeInitHost`, `nativeSetSurface`, `nativeInput`, `nativeFrames`.
- Testado no PC: só verificação de sintaxe de `android_host.cpp` com cabeçalhos falsos de EGL/Android (não há EGL aqui). O núcleo da mini-JVM não foi mexido.
- NÃO testado no aparelho: tudo isto (EGL, gl4es, SurfaceView, toque). Riscos: gl4es pedir algo que não prevejo na 1ª chamada GL; configuração EGL; Mali-G71 com GLES 2.

### Rodada seguinte: log do aparelho -> "GL11 not supported"
- Log real: gl4es carregou (`versão=2.1 gl4es wrapper 1.1.5 renderizador=Mali-G71`), mas o LWJGL falhou em `ContextCapabilities.initAllStubs` com `GL11 not supported`
  (isso acontece quando algum ponteiro de função GL11 volta 0). Hipótese: `gl4es_GetProcAddress` não conhece algum nome.
- `android_host.cpp`: `glProc` agora tenta primeiro `dlsym(gl4es, nome)` (o gl4es exporta cada função GL com o próprio nome) e só depois a tabela `gl4es_GetProcAddress`.
  Nomes que continuarem sem função aparecem no log como `[tela] gl4es sem a função: <nome>` (até 60). Isso é o diagnóstico se ainda falhar.
- Não testado no aparelho. Os `[exc]` de Unsafe/`address` do MemoryUtil e `ExternalMouseReader` são esperados (o LWJGL tenta caminhos e cai no certo).

## Correção: nomes de função GL com lixo ("glBitmapg", "glEnableglEnd") — GL11 not supported
- Causa: o atalho C++ de `MemoryUtil.encode` (glfw.inc) devolvia um ByteBuffer direto com tamanho exato, sem o `\0` final.
  O nativo lê o nome da função como string C (dlsym no gl4es) e passava do fim do buffer, pegando a string vizinha na memória.
  As funções cujo vizinho calhava de ser lixo (glBitmap, glEnable, glGetTexLevelParameterfv/iv) não eram achadas e o
  LWJGL concluía "GL11 not supported" (Display.create falha → "No OpenGL context found").
- Correção: o buffer do atalho ganha um byte 0 depois do limite (capacidade/limite visíveis ao Java não mudam) e todo
  ByteBuffer direto passa a ter 8 bytes zero de folga (`newBuf`).
- Também corrigido: o cache de getstatic (`cvSet`) guardava `System.out/err` por ponto de uso e ignorava `System.setOut/setErr`
  feitos depois (o `TestIo` pegou). `System.out/err` não são mais cacheados.

## Rodada: toque estourando o buffer + Gson/reflexão genérica (opções não salvavam)
- **Crash `BufferOverflowException` em `GLFWDisplay.readMouse`** (ao tocar/arrastar): o `Mouse.readBuffer` do LWJGL 2 cabe 50 eventos
  (22*50 bytes; teclado 18*50) e o nativo escrevia até 512 por poll. Agora (`glfw.inc`, `GF_EVT_CAP = 50`): movimentos seguidos são
  juntados (última posição / soma dos deltas com o cursor preso / soma da rolagem) e, se ainda encher, botões têm prioridade sobre movimento.
  Algoritmo validado isolado (arrasto de 300 movimentos, 200 cliques alternados, rolagem).
- **"ERROR Failed to save options" (Gson NPE)**: faltava `Class.getGenericSuperclass()` e o JDK nativo não tinha hierarquia
  (`Collection.class.isAssignableFrom(ArrayList.class)` dava false). Novo `minijvm/reflect.inc`:
  - hierarquia (super + interfaces) das classes nativas (ArrayList, HashMap, Integer, String...), interfaces do JDK marcadas como interface
    (`Class.isInterface`, `getSuperclass()==null` para interface) e assinaturas genéricas do JDK 8 (`ArrayList<E> extends AbstractList<E> implements List<E>...`);
  - `Class.getInterfaces/getGenericSuperclass/getGenericInterfaces/getTypeParameters/getTypeName`, `Field.getGenericType` com o atributo `Signature`;
  - objetos `ParameterizedType/TypeVariable/WildcardType/GenericArrayType` (toString/equals/hashCode como no JDK 8), usados pelo Gson (`TypeToken`, `new TypeToken<List<String>>(){}`).
  Testado contra o Java real (`TestReflect`, 56 linhas, inclui uma réplica do `$Gson$Types.getGenericSupertype`).
- Medido no aparelho (menu): 2,5–11 M ops/s. Pontos quentes: `GLContext.getCapabilities()` (750 mil chamadas em 22 s, uma por chamada GL) e o desenho de texto
  (`bbu.a(IZ)F`, glVertex3f/glTexCoord2f). Candidatos a otimização: atalho C++ para `GL11.glXxx` sem passar por `getCapabilities()`, cache de resolução de métodos.

## mini-JVM — threads de verdade (01/12/2026)
Motivo: "Create New World" travava (Netty/servidor integrado precisam de threads). Novo `minijvm/threads.inc`.
- Cada thread Java é uma thread do sistema, mas só UMA roda por vez (bastão). Troca quando bloqueia (sleep, wait, join, park,
  monitor ocupado, BlockingQueue vazia, Future pendente) e a cada ~3000 chamadas de método (preempção). Dentro de callbacks
  C++ -> Java (comparadores, hashCode) e <clinit> não há preempção. Pilha de 24 MB por thread.
- `Thread`: start/run/join/sleep/yield/interrupt/isAlive/getId/daemon/UncaughtExceptionHandler; `synchronized` (bloco e método)
  com monitores reentrantes; Object.wait/notify/notifyAll; LockSupport.park/unpark; ThreadLocal por thread.
- java.util.concurrent: ReentrantLock/ReadWriteLock/Condition de verdade, LinkedBlockingQueue take/poll(timeout)/put/drainTo,
  PriorityQueue/PriorityBlockingQueue, Executors (pools simples), Future, Executors.callable/defaultThreadFactory,
  Atomic{Integer,Long,Reference}FieldUpdater, Selector/SelectorProvider "vazios" (para o Netty construir os event loops).
- Também: File.renameTo, Runtime.exec (IOException), ServerSocket (stubs), Class.getPackage/getCanonicalName, LogRecord.set*.
- System.exit ou erro fatal em qualquer thread encerra o programa; "[thread] impasse" lista as threads se todas travarem.
- Testes (comparar com o Java real): tests-jvm/TestThreads, TestSpin (espera ocupada + System.exit em thread), TestNettyLike.
- NativeBench.java mede o custo das chamadas a métodos nativos do JDK (próxima otimização: resolver o nativo uma vez por ponto de chamada).

## Correção: servidor integrado travava em "Loading world" (KeyPairGenerator)
- Log: `[faltando] java/security/KeyPairGenerator.getInstance` -> `NullPointerException ... KeyPairGenerator.initialize` em `pt.b()` -> `ERROR MinecraftServer Encountered an unexpected exception`.
  O `MinecraftServer` gera um par RSA ao iniciar (mesmo em um jogador); sem ele a thread do servidor morria e a tela ficava em "Loading world".
- `misc.inc`: `KeyPairGenerator.getInstance/initialize/generateKeyPair/genKeyPair/getAlgorithm` e `KeyPair.getPublic/getPrivate`.
  As chaves são bytes aleatórios com o tamanho de um RSA real (público X.509: 162 bytes em 1024 bits, 294 em 2048); só servem ao login online, que não é usado.
  Algoritmo desconhecido -> `NoSuchAlgorithmException`; `InvalidParameterException` registrada.
- Teste no PC (igual ao Java real): `TestKeyPair`. Regressão completa ok (só as 2 diferenças esperadas: TestBatch, TestFile).
- NÃO testado no aparelho: o resto da subida do servidor (mundo, `ThreadedFileIOBase`, etc.) só aparece no próximo log.

## Correção: criar mundo (level.dat corrompido, Thread.getStackTrace, newSetFromMap) — 01/12/2026
Log do aparelho: `ZipException: Not in GZIP format` ao ler `saves/New World/level.dat`; `[faltando] Thread.getStackTrace [objeto: lj]`;
`[faltando] Collections.newSetFromMap`; depois `NullPointerException (length)` em `k.a(I)I` na thread "Server thread".
Lido o bytecode do 1.7.10 (`k` = CrashReportCategory): `k.a(I)` usa o `StackTraceElement[]` vindo de `Thread.getStackTrace()` (que devolvia null).
Ou seja: algum `ahb.a(III)` (World.getBlock) lançou uma exceção, o jogo foi montar o relatório de crash e morreu no NPE. O erro de verdade fica visível agora.
- **GZIPOutputStream / DeflaterOutputStream não existiam**: o jogo "gravava" o `level.dat` vazio. `io.inc`: novos, comprimem com zlib (gzip/zlib) ao `finish()`/`close()` e escrevem no fluxo de baixo (arquivo, ByteArrayOutputStream...). `GZIPInputStream` de arquivo vazio dá `EOFException` como no Java.
- `Thread.getStackTrace()` para threads de verdade (a atual e as outras); `Collections.newSetFromMap`.
- Teste no PC igual ao Java real: `TestWorldIo` (escreve/lê `level.dat` como o `CompressedStreamTools`, renameTo, gzip em memória, erros). Regressão: só as 2 diferenças esperadas.
- **Apague a pasta `saves/New World`** (em `files/game/mc/saves/`): ela tem `level.dat` vazio/ruim da tentativa anterior.
- NÃO testado no aparelho: a geração do mundo em si. Se a próxima tentativa cair, o log traz o relatório de crash com a exceção real.

## Correção: arquivos de região do mundo (RandomAccessFile) — 01/12/2026
Log: `[faltando] java/io/RandomAccessFile.length()J / writeInt(I)V` em `aqh.<init>` (RegionFile) -> "Erro fatal ... método não implementado chamado em laço (1000x)".
O servidor já passou do `KeyPairGenerator`, do `getStackTrace` e do GZIP; agora lê/cria `region/r.X.Z.mca`.
- **`java.io.RandomAccessFile` novo** (`misc.inc`, sobre descritor de arquivo): construtor (File|String, "r"/"rw"/"rws"/"rwd"), `length`, `setLength`, `seek`, `getFilePointer`,
  `skipBytes`, `read` (3 formas), `readFully`, `readInt/Long/Short/UnsignedShort/Char/Byte/UnsignedByte/Boolean/Float/Double`, `write` (3 formas), `writeInt/Long/Short/Char/Byte/Boolean/Float/Double/Bytes`, `close`.
  Big-endian como o Java; EOFException ao ler além do fim; "r" não deixa escrever; arquivo inexistente/pasta -> FileNotFoundException.
- **Subclasse Java de `ByteArrayOutputStream`** (o `RegionFileChunkBuffer` do jogo): `DataOutputStream(DeflaterOutputStream(buffer))` agora chama o `close()` da subclasse ao fechar a cadeia,
  e os campos protegidos `buf` / `count` lidos pela subclasse funcionam (`minijvm.cpp`, getfield).
- Testes no PC iguais ao Java real: `TestRaf`, `TestBaosSub`. Regressão: só as 2 diferenças esperadas.
- Se o log ainda mostrar `EOFException ... level.dat`: a pasta `saves/New World` antiga (com `level.dat` vazio) continua lá. **Apague-a** antes de criar o mundo.
- NÃO testado no aparelho.

## Servidor integrado: TreeSet/TreeMap ordenados, spawn rápido, itens do log — 01/12/2026
Log do aparelho (Singleplayer → Create New World): o servidor subiu na thread "Server thread" mas (1) gerar a área de spawn levou mais de 3 min,
(2) "Exception ticking world / NullPointerException: d" depois de `[faltando] TreeSet.first()`, (3) cliente: `LocalAddress.hashCode` / `String.hashCode` NPE
depois de `[faltando] StringBuilder.substring(I)`. Conferido no `1_7_10.jar` real (javap): `MinecraftServer.g()V` = initialWorldChunkLoad.
- **TreeSet/TreeMap agora ORDENAM** (`tree.inc`; antes eram HashSet/HashMap na ordem de inserção!). O servidor precisa disso: `pendingTickListEntriesTreeSet`
  (NextTickListEntry.compareTo: horário, depois id) decide a ordem dos ticks de água/fogo/redstone. Ordem natural (compareTo) ou `Comparator`; busca binária;
  `first/last/pollFirst/pollLast/floor/ceiling/higher/lower` (+`Key`/`Entry` no mapa), `headSet/tailSet/subSet`, `headMap/tailMap/subMap`, `descendingSet/Map/KeySet`,
  `descendingIterator`, `comparator()`. Visões são cópias (não "vivas"). `Entry.setValue` agora escreve de volta no mapa (valia para qualquer Map).
- **Comparadores nativos**: `Collections.reverseOrder([cmp])`, `Comparator.naturalOrder()/reverseOrder()`, `String.CASE_INSENSITIVE_ORDER`, `.compare()/.reversed()`.
- **Spawn rápido**: o bytecode de `MinecraftServer.g()V` é ajustado em memória ao carregar a classe: de 25x25 = 625 chunks (-192..192) para 5x5 = 25 (`SPAWN_PRELOAD_BLOCKS = 32`
  em `extra.inc`; o jar não é alterado). O resto do mapa gera sob demanda quando o jogador anda. Log: `[servidor] pré-carga do spawn reduzida: 5x5 chunks`.
  Testado no `MinecraftServer.class` real: 2/3/2 constantes trocadas.
- **StringBuilder**: `substring(I)/(II)`, `subSequence`, `lastIndexOf`, `replace(int,int,String)` (o `LocalAddress` do Netty usa `buf.substring(6)`).
- **Class.isAnnotationPresent** de verdade (lê `RuntimeVisibleAnnotations` da classe; o Netty usa `@Sharable`); `getAnnotation(s)` -> null/vazio.
- **SecureRandom** (é um Random: `nextLong/nextInt/nextBytes`...), `Random.nextBytes`; **java.util.Formatter** (`format`, `toString`, `out`, alvo StringBuilder/PrintStream).
- **Exceções de rede/nio** que o Netty carrega (`ClosedChannelException`, `NotYetConnectedException`, `ConnectException`, `SocketException`, `UnknownHostException`...), `setStackTrace` guarda o valor.
- Testes no PC iguais ao Java real: `TestTree` (34 linhas). Regressão: Io, Io2, Misc, Iface, Bits, Reflect, Time (6 fusos).
- Sobre o log: as `[exc] NumberFormatException: For input string: "true"` em `agz.a(String)` são do `GameRules` do jogo (`Integer.parseInt("true")` capturado) — normais.
- Ainda não: som (OpenAL: `AL.resetNativeStubs`; o SoundSystem espera 30 s e cai em "No Sound"), desempenho da geração de chunks (hot spots: `apx.b()V`, `apx.a(III)`, `qd.*`).
- NÃO testado no aparelho. Apague `saves/New World` (e crie de novo) se a pasta estiver com restos da tentativa anterior.

## mini-JVM — mundo carregando rápido (01/12/2026)
- (`KeyPairGenerator` já existia no seu zip; mantido.)
- `MinecraftServer`: ao carregar a classe, as constantes `sipush ±192/±196` do laço de pré-carga do spawn viram ±32 (5x5 = 25 chunks em vez de 625). Log: `[mc] raio de pré-carga do spawn reduzido`.
- `options.txt` leve criado só se não existir (renderDistance:2, gráficos simples, sem partículas/nuvens/sombras).
- `ClassLoader.findLibrary` → null (OpenAL deixa de dar NPE).
- Chamadas nativas do JDK: atalho direto na pilha (Math.*, Float/Double bits, Random.nextInt/Float/Double, List.get/size) + cache de "sem Method" por Ref (não refaz findMethod/ensureInit). Batimento mostra os nativos mais chamados.

## mini-JVM — log do aparelho: busca de spawn, shuffle/getProperties/binarySearch (01/12/2026)
- Log: 51–122 s gastos em `mt.b(Lahj;)V` (createSpawnPosition → `aqo.a(II)Z` → gera um chunk por tentativa). `extra.inc`: `patchSpawnSearch` limita o laço a 8 tentativas (sipush 1000 → 8).
- Novos: `Collections.shuffle(List[,Random])` (mesma sequência do Java), `System.getProperties()` (cópia mutável), `Arrays.binarySearch` (todos os tipos, faixa e Comparator), `GraphicsEnvironment.isHeadless()` = true.
- Diagnóstico: cada `[faltando]` agora mostra a thread e a pilha; o batimento lista todas as threads (estado + 5 quadros) — mostra quem trava quando o GL fica em 0.
- Removida a minha redução de spawn (a sua, `patchSpawnPreload`, já cobre).

## mini-JVM — conexão local travada / Selector.wakeup (01/12/2026)
- Log: mundo criado em ~32 s (spawn limitado funcionou); depois "Client thread" em WAIT dentro de `Bootstrap.connect().syncUninterruptibly()` (`ej.a(SocketAddress)`), servidor rodando, loops Netty em PARK.
- Bug: `Selector.wakeup()` só marcava um flag e NÃO acordava uma thread já parada em `select()`; cada salto entre threads do Netty podia custar até o timeout inteiro (ou ficar parado para sempre em `select()` sem timeout). Agora `wakeup` acorda de verdade (permit na thread parada).
- `NamingManager.setInitialContextFactoryBuilder` (Patchy) vira no-op; batimento mostra RSS e nº de objetos Java (o jogo "cai" sem erro no log pode ser o Android matando o app por memória — não há GC).
- NÃO testado no aparelho.

## mini-JVM — StackOverflowError ao conectar (01/12/2026)
- Log (v5): spawn/mundo ok em ~26 s; depois, na "Client thread", `Bootstrap.<clinit>` (ej.a(SocketAddress) = provideLocalClient) → `StackOverflowError` → crash report. `NamingManager.setInitialContextFactoryBuilder` ainda aparecia como [faltando]: o no-op estava depois do filtro `java/` em `concStatic`; movido para antes.
- `soe()`: todo StackOverflowError (limite 1800 quadros ou arena cheia) imprime `[pilha] ... topo:` com os 14 quadros do topo, para achar a recursão.
- Memória: RSS passou de 466 MB (6 s) para 1,3–1,4 GB (11–26 s) — arrays `int[]` ocupam 16 bytes por elemento (Value). Risco de o Android matar o app; reduzir é o próximo passo se acontecer.

## mini-JVM — recursão infinita em super.hashCode() (01/12/2026)
- Log (v6): `StackOverflowError` na thread "Netty IO #1", topo = `io/netty/util/UniqueName.hashCode()I` repetido. O Netty faz `hashCode() { return super.hashCode(); }`; o `invokespecial Object.hashCode` caía em `hashOf`, que chama o `hashCode` sobrescrito de novo.
- `nat("java/lang/Object")`: para classes Java comuns, `hashCode`/`equals`/`toString` do Object agora são os de identidade (`Classe@hex`). Teste `TestSuper` (igual ao Java real; antes dava SOE).

## mini-JVM — java.awt.Color e `new ThreadPoolExecutor` (01/12/2026)
Log do aparelho (mundo já criado e jogador no mundo!): `[faltando] java/awt/Color.getHSBColor(FFF)` -> `NullPointerException: java/awt/Color.getRGB` em `ahu.a(F)I` (cor do céu) -> crash `Unexpected error`;
e `[faltando] ExecutorService.submit(Runnable) [objeto: ThreadPoolExecutor]` em `brj.a(GameProfile,...)` (skin do jogador).
- `misc.inc`: `java.awt.Color` mínimo — `getHSBColor`, `HSBtoRGB`, `RGBtoHSB` (mesmas contas em float do JDK), construtores `(I)`, `(III)`, `(IIII)`, `(IZ)`, `getRGB/getRed/getGreen/getBlue/getAlpha/equals/hashCode`.
- `threads.inc` + `minijvm.cpp`: `new ThreadPoolExecutor(core, max, keepAlive, unit, fila[, ThreadFactory][, handler])` agora vira um pool de verdade (antes só `Executors.newXxx` funcionava): `submit`/`execute`/`shutdown`/`awaitTermination` etc. Fila ilimitada => 1 thread no mínimo (como o Java).
- Teste no PC igual ao Java real: `TestColorPool`. Regressão: só as 2 diferenças esperadas (TestBatch, TestFile).
- NÃO testado no aparelho.

## Rodada: format posicional, construtores de box, subclasses de lock
- `String.format` aceita `%n$` (posicional) — corrige o toast "formato %$ não suportado".
- `new Byte/Short/Integer/Long/Float/Double/Boolean/Character(...)` viram N_BOX (corrige `Byte.byteValue()` faltando).
- `concObj`: subclasse Java de ReentrantLock etc. usa a classe nativa ancestral (Guava LocalCache$Segment).
- Testado no PC (TestBoxFmt + suíte). NÃO testado no aparelho.
- Ainda faltando: AQS (AbstractFuture$Sync), URL, AbstractSet.isEmpty em subclasses, AL.resetNativeStubs, tela preta no mundo.
