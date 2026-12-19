> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.

# Xphasor: resumo em português

Extensão RISC-V customizada com quatro instruções para o processamento de sinal de uma **PMU**
(unidade de medição fasorial sincronizada). Para cada canal e cada amostra, uma única instrução
atualiza uma DFT deslizante exata em inteiros e o **filtro de referência da classe P da norma
IEC/IEEE 60255-118-1**. O software lê o resultado na taxa de relatório e calcula magnitude,
ângulo, frequência e ROCOF, também em inteiros. É feita para núcleos RV32 pequenos em
medidores de baixo custo, como os de redes de distribuição e baixa tensão.

## Instruções

Todas são do tipo R, com opcode CUSTOM-0 e `funct7 = 0000010`.

| Instrução | funct3 | O que faz |
| --- | --- | --- |
| `phs.push` | 000 | amostra de um canal: linha de atraso, DFT deslizante (S1) e somas das janelas A e B; devolve a amostra que sai da janela |
| `phs.tick` | 001 | fim do período de amostragem: índice de fase, abertura e zeragem das janelas |
| `phs.rd` | 010 | lê S1, A ou B (48 bits, em duas leituras) ou a palavra de informação |
| `phs.sync` | 011 | alinha o índice de fase no pulso PPS do GPS e zera o estado |

`funct3 = 1xx` é reservado e gera instrução ilegal.

- **Parâmetros (generics em VHDL):** `NS` amostras por ciclo nominal (padrão 80, ou seja
  4.800 amostras/s em 60 Hz) e `NCH` canais (padrão 8).
- **Estado:** por canal, a linha de atraso com as últimas NS amostras e três acumuladores
  complexos de 48 bits (S1, A e B). Nenhum CSR novo.
- **Detalhe que importa:** a DFT deslizante soma e retira exatamente os mesmos produtos
  inteiros. Por isso ela é exata e não acumula erro com o tempo, que é o defeito clássico da
  DFT deslizante em ponto fixo.
- **Duas janelas:** uma janela de um ciclo da DFT já é o filtro triangular de dois ciclos da
  norma. Somar duas janelas separadas por um quarto de ciclo cancela a ondulação em duas vezes a
  frequência da rede, que aparece fora da frequência nominal.

## Resultados

- **Qualidade (simulação bit a bit, `quality.md`):** todos os testes da classe P que rodamos
  passam. O TVE em regime fica em até 0,002 % (limite 1 %). Harmônicos, modulação, rampas e
  degraus também passam. As margens mais apertadas são dinâmicas e vêm da diferença entre
  relatórios no software: resposta do ROCOF ao degrau em 3,8 ciclos (limite 4,0) e erro de
  frequência na rampa de 0,0084 Hz (limite 0,01). Os sinais são ideais, com 16 bits.
- **Velocidade (NEORV32 completo em simulação, `benchmarks.md`):** **28,5 ciclos por
  canal-amostra contra 297,4** em C direto com acumuladores de 64 bits. Essa conta
  mede só o laço por amostra. A chamada inteira, medida no servidor da ExtenSilica, fica **4,8
  vezes mais rápida** em tempo. Para uma PMU de 8 canais, 4.800 amostras/s e 60 relatórios/s
  num núcleo de 100 MHz, a carga da CPU cai de 12,9 % para 2,5 % (5,1 vezes).
- **Custo em hardware (ECP5, `synthesis.md`):** dentro do NEORV32 completo, **+1.063 LUT4, +893
  flip-flops, 2 blocos de RAM e 2 DSPs**. A unidade sozinha chega a 94–96 MHz. Em nenhuma das três
  rodadas de place-and-route ela virou o caminho crítico do SoC.
- **Concordância:** o RTL dentro do NEORV32 completo, o modelo em C e o modelo em Python do estudo
  imprimem os mesmos relatórios, bit a bit.

## Verificação

- Modelo de referência em Python e duas sequências de vetores com estado: 1.867 vetores na
  configuração padrão (NS = 80, NCH = 8) e 350 numa segunda (NS = 15, NCH = 4).
- Testbench VHDL no GHDL, que confere resultado, latência de 5 ciclos e as 6 codificações
  reservadas.
- Teste de mutação: seis erros plantados no RTL durante o desenvolvimento foram todos pegos. O
  `tests/run.sh` repete um deles.
- Firmware rodando no NEORV32 v1.13.8.2 completo em simulação: 800 verificações, 0 erros.

## Limites

- Tudo foi verificado em simulação. Não houve teste em placa, com ADC real nem com relógio GPS.
- Conformidade com a classe P foi simulada com sinais ideais. Não é certificação.
- Os limites são os da edição de 2018 da norma. Lemos diretamente o texto de 2011; os valores de
  2018 que diferem dele vieram de artigos que testam contra a edição de 2018. A norma está em
  revisão desde novembro de 2025.
- A matemática não é nova: o filtro é o da norma, a DFT deslizante modulada é de Duda (2010) e o
  cancelamento com atraso de um quarto de período já foi publicado (DiQ-IpDFT). O que a Xphasor
  acrescenta é a interface: uma instrução RV32 que faz a atualização por amostra e por canal do
  estimador de sincrofasor, com semântica inteira exata. Não encontramos essa interface, mas a
  busca foi na web aberta, não uma busca formal de patentes.
- Ficam fora da versão 0.1.0: fasores de harmônicos, classe M, quadros C37.118.2, sequência
  positiva e disciplina de relógio.

Especificação completa (em inglês): [`spec.md`](spec.md).
