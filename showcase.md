---
title: 山径上的观测站
tags: [观测, 气象]
station_count: 3
---

# 山径上的观测站

清晨六点，山谷里的云刚刚散开。我们沿着北坡铺设了三台传感器，把 **温度、湿度与风速** 写进同一份记录。数据以 `UTF-8` 保存，时间采用当地时区。

> 每小时看一次曲线，不如在日出时站到山脊上，亲自感受一次风向的变化。

## 清晨读数

| 观测点 | 海拔 | 气温 | 天气 |
| :--- | ---: | ---: | :--- |
| 溪谷 | 420 m | 16.8 °C | 薄雾 |
| 松林 | 860 m | 13.2 °C | 晴间多云 |
| 山脊 | 1,240 m | 9.5 °C | 西北风 |

## 从记录到曲线

下面的 Python 片段把三次读数换算成平均值。完整的[现场记录](#现场记录)附在后面。

```python
# 每个观测点返回一次读数
samples = [16.8, 13.2, 9.5]
mean = sum(samples) / len(samples)
print(f"平均气温：{mean:.1f} °C")
```

### 接入实时数据

```ts
const station = "pine-forest";
const url = new URL(`https://example.org/stations/${station}/measurements?interval=hourly&units=metric&timezone=Asia%2FShanghai`);
const response = await fetch(url);
if (!response.ok) throw new Error("读取失败");
```

## 计算与告警

设每座站的温度为 $T_i$，三站的平均温度为 $\bar{T}$。

$$
\bar{T} = \frac{1}{n} \sum_{i=1}^{n} T_i = \frac{16.8 + 13.2 + 9.5}{3} \approx 13.17\,^{\circ}\mathrm{C}
$$

每条读数都要经过校验，异常值单独保存，便于回溯。

~~~mermaid
flowchart LR
    A[接收读数] --> B{超过阈值?}
    B -->|是| C[发送告警]
    B -->|否| D[记录数据]
~~~

### 上传过程

~~~mermaid
sequenceDiagram
    participant A as 山脊站
    participant B as 数据中心
    A->>B: 上传温度
    B-->>A: 确认接收
~~~

### 三站温度对比

~~~svg
<svg xmlns="http://www.w3.org/2000/svg" width="480" height="115" viewBox="0 0 480 115">
  <rect width="480" height="115" rx="8" fill="#243b4b"/>
  <path d="M80 25 H405 M80 57 H335 M80 89 H264" stroke="#8ed8ca" stroke-width="12"/>
  <g fill="#f2f1e9" font-size="15"><text x="20" y="30">溪谷</text><text x="20" y="62">松林</text><text x="20" y="94">山脊</text></g>
</svg>
~~~

## 现场记录

![清晨的山脊与三座气象观测站](share/ridge.png)

### 出发前

- [x] 校准温度计，确认时钟同步
- [x] 将电池换成备用组
- [ ] 核对山脊的风速读数

### 回程

1. 收回记录卡，按观测点分类。
2. 比较两组数据：
   - 忽略传感器预热的前两分钟。
   - 单独标记 *阵风* 与 ~~异常~~ 待核实的数值。
3. 写下当时看到的云层高度。

---

参考：[世界气象组织](https://wmo.int/zh-hans) · 本地预览：http://localhost:4321，或[返回读数](#清晨读数)。
