(() => {
  const TOTAL = 59;
  const SCENES = [
    { start: 0, end: 12, no: "01", title: "云边端协同架构" },
    { start: 12, end: 32, no: "02", title: "完整就医流程" },
    { start: 32, end: 48, no: "03", title: "全流程协同闭环" },
    { start: 48, end: 59, no: "04", title: "未来展望 · 可信演进" }
  ];
  const flowCopy = [
    [0, "手环触碰节点", "轻交互触发身份读取"],
    [2.2, "边缘节点读取身份", "匿名标识安全解析"],
    [3.7, "请求上传云端", "患者任务进入调度队列"],
    [5.2, "云端处理任务", "路径计算与状态同步"],
    [6.8, "指令返回边缘", "导航结果实时下发"],
    [8.3, "P4 屏幕更新", "二维地图与方向箭头刷新"],
    [9.8, "S3 箭头转向", "实体导向完成响应"]
  ];
  const journeyCopy = [
    "正在建立匿名身份映射", "手环已激活，进入院内引导", "临时任务插入，原任务自动后移", "SOS 提醒已同步至总站", "诊后 H5 已生成，记录随时可查"
  ];
  const stage = document.getElementById("stage");
  const sceneEls = [...document.querySelectorAll(".scene")];
  const sceneDots = [...document.querySelectorAll(".scene-dots i")];
  const journeyCards = [...document.querySelectorAll(".journey-card")];
  const sceneNo = document.getElementById("sceneNo");
  const sceneTitle = document.getElementById("sceneTitle");
  const clockText = document.getElementById("clockText");
  const clockProgress = document.getElementById("clockProgress");
  const flowIndex = document.getElementById("flowIndex");
  const flowTitle = document.getElementById("flowTitle");
  const flowDetail = document.getElementById("flowDetail");
  const flowDots = document.getElementById("flowDots");
  const journeyStatus = document.getElementById("journeyStatus");
  let origin = performance.now();
  let lastScene = -1;

  flowCopy.forEach(() => flowDots.appendChild(document.createElement("i")));

  function restartAnimations(el) {
    el.classList.remove("active");
    void el.offsetWidth;
    el.classList.add("active");
  }

  function activateScene(index) {
    sceneEls.forEach((el, i) => {
      if (i === index) restartAnimations(el); else el.classList.remove("active");
    });
    sceneDots.forEach((dot, i) => dot.classList.toggle("active", i === index));
    sceneNo.textContent = SCENES[index].no;
    sceneTitle.textContent = SCENES[index].title;
    lastScene = index;
  }

  function updateSceneOne(local) {
    let active = 0;
    flowCopy.forEach((item, i) => { if (local >= item[0]) active = i; });
    flowIndex.textContent = String(active + 1).padStart(2, "0");
    flowTitle.textContent = flowCopy[active][1];
    flowDetail.textContent = flowCopy[active][2];
    [...flowDots.children].forEach((dot, i) => dot.classList.toggle("on", i <= active));
  }

  function updateSceneTwo(local) {
    const thresholds = [0, 4.6, 9.4, 14.8];
    let phase = 0;
    thresholds.forEach((t, i) => { if (local >= t) phase = i; });
    journeyCards.forEach((card, i) => {
      card.classList.toggle("is-active", i === phase);
      card.classList.toggle("is-done", i < phase);
    });
    let copyIndex = phase;
    if (local >= 13.4 && local < 14.8) copyIndex = 3;
    journeyStatus.textContent = journeyCopy[copyIndex];
  }

  function tick(now) {
    let elapsed = (now - origin) / 1000;
    if (elapsed >= TOTAL) {
      origin = now;
      elapsed = 0;
      lastScene = -1;
    }
    const sceneIndex = SCENES.findIndex(s => elapsed >= s.start && elapsed < s.end);
    const index = sceneIndex < 0 ? 3 : sceneIndex;
    if (index !== lastScene) activateScene(index);
    const local = elapsed - SCENES[index].start;
    if (index === 0) updateSceneOne(local);
    if (index === 1) updateSceneTwo(local);
    clockText.textContent = `00:${String(Math.floor(elapsed)).padStart(2, "0")}`;
    clockProgress.style.width = `${(elapsed / TOTAL) * 100}%`;
    requestAnimationFrame(tick);
  }

  document.getElementById("replay").addEventListener("click", () => {
    origin = performance.now();
    lastScene = -1;
  });

  function fit() {
    const scale = Math.min(innerWidth / 1920, innerHeight / 1080);
    stage.style.setProperty("--scale", scale);
  }
  addEventListener("resize", fit);
  fit();
  requestAnimationFrame(tick);
})();
