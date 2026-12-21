# MistyShot

Screenshots no Windows que convertem HDR → SDR sem deixar a imagem lavada.

- **PrtSc**: captura a janela em foco (jogo em janela sem bordas, por exemplo).
- **Ctrl+PrtSc**: congela a tela; arraste um retângulo, clique numa janela,
  ou Enter para o monitor inteiro. Esc cancela.
- Atalhos configuráveis em `%APPDATA%\MistyShot\settings.ini`
  (`hotkeyWindow=`, `hotkeyRegion=`, ex.: `Ctrl+Shift+P`, `Alt+F12`). Log em `log.txt` na mesma pasta.
- Salva PNG em `Imagens\MistyShot` e copia para a área de transferência.
- Menu da bandeja: PNG 16 bits, guardar o original HDR (.jxr), brilho da
  conversão, iniciar com o Windows.

O Windows 11 entrega o PrtSc à Ferramenta de Captura antes de qualquer atalho
registrado, então combinações com PrtSc usam um hook de teclado que consome só
essas teclas (Alt+PrtSc e Win+PrtSc continuam com o Windows). Não precisa
mudar nada nas configurações do Windows.

## Como a conversão funciona

1. Captura em FP16 (scRGB) pelo Windows.Graphics.Capture: nada é cortado em
   8 bits pelo Windows (é isso que lava as screenshots comuns).
2. Divide pelo brilho de conteúdo SDR do monitor: o que é SDR volta idêntico,
   bit a bit, e sombras/meios-tons ficam como estavam na tela.
3. Highlights acima do branco SDR são comprimidos no domínio PQ, preservando
   o matiz, até o pico da imagem (limitado ao pico real do monitor). O joelho
   se adapta ao quanto de highlight existe.
4. Cores fora do sRGB são dessaturadas em direção à própria luminância.
5. Dither só nos pixels que a curva alterou.

## Build

Windows, VS 2022 Build Tools e CMake:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
build\Release\tonemap_test.exe
```

O núcleo (`src/core`) e os testes também compilam no Linux:
`g++ -std=c++20 -pthread src/core/tonemap.cpp tests/tonemap_test.cpp && ./a.out`.

`mistyshot.exe --shot arquivo.png` captura o monitor principal sem interface
e escreve um relatório em `arquivo.png.txt` (para testes).
