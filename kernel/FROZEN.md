# ⏸️ kernel/ — prototipo CONGELADO (22-dic-2026)

**Decisión**: el puerto bare-metal del filesystem (`kzeros.c`, `kshell.c`,
`keditor.c`, `arch/`) queda **congelado como prototipo** hasta la etapa
PROMETEO del proyecto Genesys. Opción B de la revisión de dic-2026.

- **El filesystem canónico es `fs/`** (lado host, con tests en
  `test_write_file.c` y `test_linkcount.c`). Todo bugfix y feature nueva
  del FS entra ahí primero.
- No añadir features aquí mientras esté congelado; los cambios que ya
  existían se preservan tal cual como referencia de diseño.
- **Camino de vuelta** (cuando se deshiele): unificar con HAL fina
  (núcleo FS único + backend de ~50 líneas por plataforma), que elimina
  la duplicación host/kernel de raíz.

Motivo: el kernel bare-metal es experimental y la VM actual arranca con
kernel de Arch + init propio; mantener dos filesystems a mano duplicaba
cada bug. Congelar protege el trabajo sin frenar el desarrollo.
