# LOUDSHOT — Instalação e teste no Windows

Estas instruções acompanham o build de validação do CI, commit `ec64dfc`.
O ZIP contém o plugin VST3 e este guia. O aplicativo Standalone não faz parte
deste artefato. O nome do build identifica o código-fonte; a versão exibida
pelo plugin continua `v1.0.0-beta1`.

## Requisitos

- Windows 10 ou 11, 64 bits.
- Uma DAW compatível com plugins VST3.

## Instalar o VST3

1. Feche a DAW.
2. Extraia `LOUDSHOT.vst3` do ZIP.
3. Copie a pasta `LOUDSHOT.vst3` para:

   ```text
   C:\Program Files\Common Files\VST3
   ```

4. Abra a DAW e atualize a busca por plugins VST3. Se LOUDSHOT não aparecer,
   reinicie a DAW e faça uma nova busca.

Se já existir uma versão de LOUDSHOT nessa pasta, feche a DAW e renomeie a pasta
existente antes de copiar a nova. Assim você pode restaurar a versão anterior.

## Fazer um teste rápido

1. Abra uma sessão e insira LOUDSHOT em uma faixa estéreo ou no barramento
   estéreo de master.
2. Reproduza um trecho de áudio.
3. Escolha um preset de plataforma — TikTok/Reels, YouTube, Spotify ou Apple —
   e ative `SMART MASTER`.
4. Observe os medidores de loudness e True Peak enquanto o áudio toca.
5. Use `A/B` para comparar o sinal processado com o sinal seco. Use `BYPASS`
   para comparar com o processamento desligado.

## Se o plugin não aparecer

- Confirme que a pasta completa `LOUDSHOT.vst3` está dentro da pasta `VST3`.
- Verifique se a DAW está fazendo a busca por VST3 de 64 bits.
- Reinicie a DAW depois de instalar e inicie uma nova busca por plugins.

## Verificar os arquivos do ZIP

O arquivo `SHA256SUMS.txt` contém os hashes SHA-256 dos arquivos do pacote.
No PowerShell, compare o hash exibido por este comando com o valor listado:

```powershell
Get-FileHash .\LOUDSHOT.vst3\Contents\x86_64-win\LOUDSHOT.vst3 -Algorithm SHA256
```

