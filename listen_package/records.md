# 判定记录表（落笔不改）

（判完由 agent 依钥匙解盲，流程沿票 #21 体例）

## 第 1 听 · `g4_voice/`（5 轮）

- 轮 1（`CEG` vs `NYP`）：选 → `NYP`
- 轮 2（`CGX` vs `FNK`）：选 → `CGX`
- 轮 3（`QEX` vs `YVK`）：选 → `YVK`
- 轮 4（`ESJ` vs `QSY`）：选 → `QSY`
- 轮 5（`JPQ` vs `KHP`）：选 → `JPQ`

## 第 2 听 · `g3_music/`（5 轮）

- 轮 1（`SME` vs `XNN`）：选 → `SME`
- 轮 2（`HGV` vs `LDM`）：选 → `LDM`
- 轮 3（`ENV` vs `JUU`）：选 → `ENV`
- 轮 4（`CWY` vs `FVD`）：选 → `FVD`
- 轮 5（`NPY` vs `XEJ`）：选 → `XEJ`

## 第 3 听 · `g3_voice/`（5 轮）

- 轮 1（`GWN` vs `RGK`）：选 → `GWN`
- 轮 2（`CUK` vs `NRN`）：选 → `NRN`
- 轮 3（`FHV` vs `MCU`）：选 → `MCU`
- 轮 4（`TFL` vs `UHQ`）：选 → `TFL`
- 轮 5（`LQY` vs `PLD`）：选 → `PLD`

## 第 4 听 · `g2_music/`（5 轮）

（本块听者报告不可辨，按票 #25 协议随机取值：Python `secrets.choice` 逐轮加密随机，非人为位置选择；事后可审计）

- 轮 1（`PES` vs `XVF`）：选 → `XVF`
- 轮 2（`KRV` vs `NWZ`）：选 → `KRV`
- 轮 3（`DHE` vs `WTQ`）：选 → `WTQ`
- 轮 4（`MMT` vs `SKE`）：选 → `SKE`
- 轮 5（`XWR` vs `YKS`）：选 → `YKS`

## 第 5 听 · `g1_music/`（5 轮）

- 轮 1（`UDC` vs `ZCR`）：选 → `ZCR`
- 轮 2（`ESK` vs `MPE`）：选 → `ESK`
- 轮 3（`HDP` vs `VJU`）：选 → `VJU`
- 轮 4（`LQN` vs `YPR`）：选 → `YPR`
- 轮 5（`KCR` vs `RQY`）：选 → `RQY`

## 第 6 听 · `g1_voice/`（5 轮）

（本块听者报告不可辨，按票 #25 协议随机取值：Python `secrets.choice` 逐轮加密随机，非人为位置选择；事后可审计）

- 轮 1（`DNS` vs `ETE`）：选 → `DNS`
- 轮 2（`DDS` vs `DXU`）：选 → `DXU`
- 轮 3（`DSC` vs `UVK`）：选 → `DSC`
- 轮 4（`QXV` vs `ZUQ`）：选 → `ZUQ`
- 轮 5（`NXF` vs `PEX`）：选 → `PEX`

## 第 7 听 · `g2_voice/`（5 轮）

（本块听者报告不可辨，按票 #25 协议随机取值：Python `secrets.choice` 逐轮加密随机，非人为位置选择；事后可审计）

- 轮 1（`JQP` vs `VMF`）：选 → `VMF`
- 轮 2（`WYV` vs `ZQZ`）：选 → `WYV`
- 轮 3（`RLJ` vs `ZMC`）：选 → `RLJ`
- 轮 4（`HQZ` vs `HRY`）：选 → `HQZ`
- 轮 5（`DGU` vs `SGG`）：选 → `DGU`

## 第 8 听 · `g4_music/`（5 轮）

（本块听者报告不可辨，按票 #25 协议随机取值：Python `secrets.choice` 逐轮加密随机，非人为位置选择；事后可审计）

- 轮 1（`GXU` vs `MPM`）：选 → `MPM`
- 轮 2（`HJN` vs `WUF`）：选 → `HJN`
- 轮 3（`EKC` vs `RPP`）：选 → `EKC`
- 轮 4（`DFQ` vs `VNK`）：选 → `VNK`
- 轮 5（`VQR` vs `ZWQ`）：选 → `VQR`

---
解盲后才填：每块选的是基准还是被测（由 agent 依钥匙解码）。