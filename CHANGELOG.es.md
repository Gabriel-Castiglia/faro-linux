# Registro de cambios

[English](CHANGELOG.md) · **Español** · [日本語](CHANGELOG.ja.md)

## 1.2.7 — 2026-12-30

- **Un equipo sin camino para ssh se ve en gris:** si después de tres mediciones fallidas no contestan el ping ni el equipo ni la
  puerta de enlace del camino (una VPN desconectada, por ejemplo), su reloj pasa a gris, conserva los últimos números y dice
  «SSH no accesible», en vez de quedar con el error. Los colores vuelven con la siguiente respuesta.
- Una respuesta puede decirlo también, con `"no_ssh":true` junto a `"off":true`.

## 1.2.6 — 2026-12-23

- **Un equipo apagado se ve en gris:** después de tres mediciones fallidas seguidas, Faro le manda un ping desde la última
  parada antes de él (este equipo, o el equipo de salto por el que pasa ssh) y otro a la puerta de enlace del camino. Si solo
  calla el equipo, su reloj pasa a gris, conserva los últimos números y dice cuándo se midieron; si también calla el
  camino, queda el error. Los colores vuelven con la siguiente respuesta.
- Una respuesta puede decir cuándo se tomaron sus números (`"measured"`, en tiempo Unix) y que son de un equipo apagado
  (`"off":true`), como en Faro para Windows 1.2.6.
- Los últimos números de cada equipo se guardan (`last.ini`), así que están cuando Faro vuelve a arrancar; y después de una
  falla que puede ser de un equipo apagado, los intentos siguientes van a un minuto uno del otro.

## 1.2.5 — 2026-12-20

- **Los pings de sesión compensan una ventana abierta a otra hora:** cuando un ping encuentra una
  ventana abierta, calcula el día que sigue y, si un ping más en el minuto siguiente al vencimiento da más límites
  nuevos en el horario de trabajo que el plan solo, deja ese ping en una línea del bloque del crontab para ese día y hora, que el ping siguiente saca. El registro dice `open 06:00 retry 06:01` y
  la configuración muestra la hora del ping extra. Cambiar el plan lo quita.

## 1.2.4 — 2026-12-16

- **Los pings de sesión siguen las ventanas de Claude al minuto:** una ventana de 5 horas ahora se reinicia cinco horas
  después del mensaje que la abre, no en la hora en punto, y el reloj y las horas sugeridas la cuentan así.
- **Medir un equipo Windows por SSH ya no espera a que termine su entrada:** Faro le pasa la sonda a PowerShell en la
  línea de comandos.
- **Las actualizaciones** ofrecen siempre el paquete amd64, el único que se publica.

## 1.2.3 — 2026-12-16

- **Actualizaciones más seguras:** la firma del autor ahora cubre el programa y su versión además del archivo, así que
  Faro instala únicamente la versión que te ofreció. Una versión publicada sin la firma nueva (`.sigv2`) solo ofrece la
  página de descarga.

## 1.2.2 — 2026-12-16

- **Tu crontab está a salvo:** cuando no se puede leer, Faro no cambia nada y lo dice, y las líneas que no están en
  UTF-8 quedan como están. El bloque de los pings no hace nada cuando Faro ya se desinstaló.
- **Actualizaciones más seguras:** el paquete se copia fuera del alcance de otros programas y se comprueba una vez más
  antes de instalarlo, así nada puede reemplazarlo mientras escribes tu contraseña. Solo se usan direcciones `https://`.
- **Los pings de sesión gastan menos:** cada uno ejecuta Claude Code sin tu configuración ni tus hooks y no guarda la
  sesión, así que es solo la palabra que dice ser. En un equipo que acaba de despertar, el ping espera un poco a que
  haya red en vez de fallar, y el motivo de un ping que falló es una sola frase.
- **La búsqueda de versiones nuevas** espera tu respuesta a la pregunta del primer arranque, y una pregunta cerrada sin
  responder vuelve a aparecer. Una búsqueda diaria que falla por falta de red se repite una hora después, y Buscar
  actualizaciones responde también mientras corre la búsqueda diaria.
- **Motivos más claros cuando falla una medición:** un inicio de sesión revocado dice que hay que ejecutar
  `claude auth login`, y un equipo Windows sin red lo dice. Un aviso que Claude Code escriba mientras renueva el inicio
  de sesión ya no hace fallar la medición.
- Un clic en el widget ya no hace parpadear las copias de las otras pantallas, y las copias minimizadas vuelven con el
  widget.
- `--lang`, `--theme`, `--opacity` y `--colours` llegan también a un Faro que ya está abierto, y `--help` nombra los dos
  temas de alto contraste.
- «Averiguarlo solo» también reconoce un equipo Windows cuyo servidor SSH abre PowerShell.
- **Pings de sesión** guarda el plan recién cuando el crontab fue aceptado, la casilla con el final de tu horario
  muestra la hora a la que Faro la corrigió, y los textos del reloj se leen con un tema de escritorio oscuro.
- Un nombre largo en japonés se corta entre caracteres, así que su equipo sigue ahí en el próximo arranque; **Medir
  cada** y **Fondo** muestran la opción más cercana cuando `faro.ini` tiene otro número.
- El paquete recomienda `cron` y trae este registro de cambios.

## 1.2.1 — 2026-12-14

- **Dos temas de alto contraste**, negro y blanco: fondo sólido, texto a pleno y colores vivos para el uso bajo, medio
  y alto, en la configuración y en el menú.

## 1.2.0 — 2026-12-14

- **Pings de sesión**, en la configuración: una palabra a Claude a las horas que elijas, de lunes a viernes o los días
  que quieras, para que las ventanas de 5 horas se abran antes de tu día y se reinicien dentro de él. Un reloj de 24
  horas dibuja tu horario y las ventanas que abren los pings, cada una de su color, con cuántos límites nuevos tiene tu
  horario; sus puntos y los extremos de tu horario se arrastran, y **Sugerir** elige las horas para tu horario. Los
  pings corren desde tu crontab, y cada uno mide primero este equipo y no envía nada si ya hay
  una ventana abierta.
- **El indicador de pings** en el widget, antes de los botones: la hora del próximo ping, o «ping apagado»; un clic
  abre los pings de sesión.
- **Ventanas que cambian de tamaño:** configuración, un equipo, pings de sesión y Acerca de crecen desde cualquier
  borde o esquina hasta un tercio más que su tamaño normal, nunca menos que él y nunca más allá de su pantalla. Acerca
  de es ahora una ventana propia, con el enlace a la página del proyecto.

## 1.1.1 — 2026-12-14

- **La opacidad del fondo**, en la configuración: la del tema, sólido, o del 90 % al 30 %.
- **Dos temas Retro**, oscuro y claro, dibujados como la pantalla de una consola portátil de antes: píxeles duros,
  letra monoespaciada, un panel con marco, y barras y anillos hechos de bloques.
- **Colores**, en la configuración: los tres colores del uso bajo, medio y alto, los del tema o uno de seis juegos.

## 1.1.0 — 2026-12-14

- **El tamaño del widget en cada pantalla**, del 75 % al 200 %, en la configuración: se elige la pantalla y después
  su tamaño. Cambia al instante, y cada copia en otra pantalla toma el tamaño elegido para su propia pantalla. Un
  widget que al agrandarse pasa el borde de su pantalla vuelve a quedar adentro.
- Guías de usuario con imágenes a mayor resolución.

## 1.0.0 — 2026-12-14

Primera versión.

- Un widget de escritorio que muestra, para cada equipo de su lista, cuánto se usó del plan de Claude con sesión
  iniciada allí: la sesión de 5 horas, la semana y el límite semanal de cada modelo (Fable, por ejemplo), con dos
  anillos y la hora de los próximos reinicios.
- Mide este equipo directamente y otros equipos (Windows, Linux, macOS) por SSH; el token de inicio de sesión nunca sale
  de su equipo, y solo vuelven porcentajes y horas. El orden de los equipos en el widget lo eliges tú.
- Avisa con tres días de anticipación que el inicio de sesión de Claude Code en un equipo está por vencer.
- Interfaz en inglés, español y japonés; cuatro temas (Noche, Océano, Papel, Arena) y un ícono en seis colores.
- Opcionalmente en todas las pantallas (X11): una copia del widget en cada pantalla, cada una recordada donde quedó;
  Restablecer la posición las vuelve a poner a la vista.
- Arranca con la sesión, queda sobre las demás ventanas si se pide (X11) y se cierra por completo.
- Un paquete Debian; se actualiza solo, comprobando la firma del autor de cada paquete nuevo, y lo instala con
  `pkexec apt-get install`.
