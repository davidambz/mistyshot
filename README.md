<div align="center">

<img src="docs/icon.png" width="128" alt="MistyShot">

# MistyShot

**Screenshots de jogos em HDR que não saem lavadas.**

Aperte <kbd>PrtSc</kbd> e o MistyShot converte HDR → SDR preservando contraste, sombras e cor:
o PNG fica igual ao que você estava vendo na tela.

[![Release](https://img.shields.io/github/v/release/davidambz/mistyshot?color=7c5cff&label=download)](https://github.com/davidambz/mistyshot/releases/latest)
[![CI](https://img.shields.io/github/actions/workflow/status/davidambz/mistyshot/ci.yml?branch=main&label=CI)](https://github.com/davidambz/mistyshot/actions/workflows/ci.yml)
![Windows 10/11](https://img.shields.io/badge/Windows-10%20%7C%2011-4b7bec)
[![License: GPL-3.0](https://img.shields.io/badge/licen%C3%A7a-GPL--3.0-8a8aa0)](LICENSE)

</div>

---

## Por que

Com o HDR do Windows ligado, a maioria das ferramentas de captura entrega imagens
**lavadas**: pretos acinzentados, cores sem vida, highlights estourados. Isso acontece
porque a imagem HDR é cortada ou reinterpretada como se fosse SDR.

O MistyShot captura a tela **em ponto flutuante (FP16)**, antes de qualquer corte, e
faz uma conversão pensada para jogos:

- 🎯 **O que é SDR volta idêntico**, bit a bit: interface, texto, desktop.
- 🌑 **Sombras e meios-tons intactos**: nada de preto lavado.
- ☀️ **Highlights comprimidos com suavidade**, preservando o matiz, só acima do branco.
- 🖥️ **Calibrado pelo seu monitor**: usa o brilho de conteúdo SDR e o pico real do painel.
- 🎨 **Cores fora do sRGB** (BT.2020 dos jogos) dessaturadas sem mudar de tom.

## Download

Baixe o **`MistyShotSetup-x.y.z.exe`** da [última release](https://github.com/davidambz/mistyshot/releases/latest)
e execute. O instalador pede permissão de administrador **uma vez** e já vem marcado
para iniciar com o Windows.

Para atualizar, rode o instalador novo por cima: ele fecha o app, substitui e abre de novo.

## Como usar

O MistyShot fica no ícone da bandeja.

| Atalho | O que faz |
| --- | --- |
| <kbd>PrtSc</kbd> | Captura a **janela em foco**, como um jogo em janela sem bordas |
| <kbd>Ctrl</kbd> + <kbd>PrtSc</kbd> | **Congela a tela** para escolher: arraste um retângulo, clique numa janela ou <kbd>Enter</kbd> para o monitor inteiro (<kbd>Esc</kbd> cancela) |

Cada captura vai para **`Imagens\MistyShot`** e para a **área de transferência**.
Clique na notificação para abrir a imagem.

> [!TIP]
> O PrtSc funciona mesmo com a opção do Windows 11 que o entrega à Ferramenta de Captura:
> o MistyShot pega só <kbd>PrtSc</kbd> e <kbd>Ctrl</kbd>+<kbd>PrtSc</kbd>.
> <kbd>Win</kbd>+<kbd>PrtSc</kbd> e <kbd>Alt</kbd>+<kbd>PrtSc</kbd> continuam com o Windows.
> Também funciona em jogos que rodam como administrador, como o Genshin Impact.

### Opções (menu da bandeja)

| Opção | |
| --- | --- |
| Copiar para a área de transferência | ligado por padrão |
| PNG 16 bits | gradientes sem banding, arquivo maior |
| Guardar também o original HDR (.jxr) | o mesmo formato da Xbox Game Bar, para reconverter depois |
| Brilho da conversão HDR | mais escuro · padrão · mais claro · bem mais claro |
| Iniciar com o Windows | |

Configurações avançadas em `%APPDATA%\MistyShot\settings.ini`:

```ini
[MistyShot]
folder=C:\Users\voce\Pictures\MistyShot
hotkeyWindow=PrtSc
hotkeyRegion=Ctrl+PrtSc   ; ex.: Ctrl+Shift+P, Alt+F12
```

## Como funciona

```mermaid
flowchart LR
    A[Janela ou monitor] -->|Windows.Graphics.Capture<br/>FP16 scRGB| B[Imagem HDR linear]
    B --> C{Pico acima do<br/>branco SDR?}
    C -->|não| D[Inverso exato do Windows<br/>÷ branco SDR]
    C -->|sim| E[Curva no domínio PQ<br/>sobre o maxRGB]
    D --> F[Gamut BT.2020 → sRGB<br/>preservando matiz]
    E --> F
    F --> G[sRGB + dither<br/>só onde mudou]
    G --> H[PNG + área de transferência]
```

<details>
<summary><b>Os detalhes</b></summary>

1. **Captura.** `Windows.Graphics.Capture` em `R16G16B16A16Float`: valores lineares em
   scRGB (1.0 = 80 nits) que podem passar de 1.0 (highlights) ou ficar negativos (cores
   fora do BT.709). Sem borda amarela e sem cursor.
2. **Âncora no branco SDR.** Tudo é dividido pelo "brilho de conteúdo SDR" do monitor
   (`DisplayConfig`). É o inverso exato do que o Windows faz com conteúdo SDR, por isso
   UI e jogos em SDR voltam bit a bit, e as sombras de jogos HDR ficam como na tela.
3. **Highlights.** Se a imagem passa do branco, o maxRGB é comprimido com uma curva
   racional no domínio PQ (perceptual), de um joelho abaixo do branco até o pico. O joelho
   se adapta: pico pouco acima do branco quase não muda nada; pico alto começa antes.
   Os mais fortes ganham um leve desvio para o branco, como no olho.
4. **Pico.** Percentil 99,9% do maxRGB (alguns pixels especulares cortam em vez de
   escurecer a imagem toda), limitado ao pico real do monitor: o que passa disso já era
   cortado na tela.
5. **Gamut.** Cores com componente negativo são dessaturadas em direção à própria
   luminância (mantém tom e brilho).
6. **Saída.** sRGB por partes, com dither TPDF só nos pixels que a curva alterou.

Testamos e descartamos o ITU-R BT.2446 Método A: com picos baixos (monitores de 300–600 nits)
ele **clareia as sombras**, justamente o efeito lavado que o MistyShot evita.

</details>

## Perguntas

**A notificação diz "SDR, sem conversão" num jogo HDR.**
O jogo provavelmente está com o HDR desligado nas opções dele: a imagem não passa do branco
SDR. Nesse caso o PNG sai idêntico ao que o Windows mostrava.

**E jogos em tela cheia exclusiva?**
Use janela sem bordas, o padrão da maioria dos jogos modernos. A tela cheia exclusiva
pode não permitir captura.

**Por que ele roda como administrador?**
O Windows esconde as teclas apertadas em janelas de administrador dos programas comuns,
então o PrtSc não chegaria em jogos como o Genshin Impact. O MistyShot é iniciado por uma
tarefa agendada com privilégio elevado (a tarefa "MistyShot" no Agendador de Tarefas), por
isso não aparece pedido de UAC ao ligar o PC nem ao abrir pelo menu Iniciar. As imagens e a
pasta continuam abrindo como o seu usuário normal.

**Onde fica o log?**
`%APPDATA%\MistyShot\log.txt`: atalhos recebidos, capturas e erros.

## Compilar

Windows com Visual Studio (ou Build Tools) e CMake:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Instalador (Inno Setup 6): `iscc installer\mistyshot.iss /DMyAppVersion=1.0.0`.

O núcleo da conversão (`src/core`) é portável e os testes também rodam no Linux.

<details>
<summary>Ferramentas de teste</summary>

- `mistyshot.exe --shot arquivo.png`: captura o monitor principal sem interface, com relatório em `arquivo.png.txt`.
- `hdrpattern <monitor>`: janela FP16 com valores conhecidos em nits (rampa, cinzas SDR, cores saturadas, BT.2020).
- `hdrpattern --check <png> <w> <h> <branco>`: amostra os patches de uma captura do padrão.
- `hdrpattern --analyze <jxr> <branco>`: estatísticas HDR de uma captura (pico, % acima do branco, % fora do BT.709).
- `tools/e2e.ps1`: teclado, mouse e capturas simulados para testes de ponta a ponta.

</details>

## Licença

[GPL-3.0](LICENSE)
