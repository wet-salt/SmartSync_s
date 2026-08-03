(() => {
  const TOTAL = 40;
  const chapters = [
    { start: 0, end: 12, no: "01", title: "云边端协同" },
    { start: 12, end: 32, no: "02", title: "完整就医流程" },
    { start: 32, end: 40, no: "03", title: "科技的温度" }
  ];
  const film = document.getElementById("film");
  const scenes = [...document.querySelectorAll(".scene")];
  const shots = [...document.querySelectorAll(".journey-shot")];
  const timelineDots = [...document.querySelectorAll(".timeline span")];
  let origin = performance.now();
  let currentScene = -1;
  let currentStep = -1;

  function activateScene(index) {
    scenes.forEach((scene, i) => {
      scene.classList.remove("active");
      if (i === index) { void scene.offsetWidth; scene.classList.add("active"); }
    });
    document.getElementById("chapterNo").textContent = chapters[index].no;
    document.getElementById("chapterTitle").textContent = chapters[index].title;
    currentScene = index;
  }

  function setJourneyStep(step) {
    if (step === currentStep) return;
    shots.forEach((shot, i) => {
      shot.classList.remove("active");
      if (i === step) { void shot.offsetWidth; shot.classList.add("active"); }
    });
    timelineDots.forEach((dot, i) => dot.classList.toggle("on", i <= step));
    document.getElementById("timelineFill").style.width = `${step * 33.333}%`;
    currentStep = step;
  }

  function tick(now) {
    let elapsed = (now - origin) / 1000;
    if (elapsed >= TOTAL) { origin = now; elapsed = 0; currentScene = -1; currentStep = -1; }
    const index = chapters.findIndex(c => elapsed >= c.start && elapsed < c.end);
    const sceneIndex = index < 0 ? 2 : index;
    if (sceneIndex !== currentScene) activateScene(sceneIndex);
    if (sceneIndex === 1) setJourneyStep(Math.min(3, Math.floor((elapsed - 12) / 5)));
    document.getElementById("timeText").textContent = `00:${String(Math.floor(elapsed)).padStart(2,"0")}`;
    document.getElementById("progress").style.width = `${elapsed / TOTAL * 100}%`;
    requestAnimationFrame(tick);
  }

  document.getElementById("replay").addEventListener("click", () => { origin = performance.now(); currentScene = -1; currentStep = -1; });
  function fit() { film.style.setProperty("--scale", Math.min(innerWidth / 1920, innerHeight / 1080)); }
  addEventListener("resize", fit); fit(); requestAnimationFrame(tick);
})();
