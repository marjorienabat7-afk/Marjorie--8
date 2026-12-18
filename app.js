import { initializeApp } from "https://www.gstatic.com/firebasejs/10.12.2/firebase-app.js";
import { getAuth, signInAnonymously, onAuthStateChanged } from "https://www.gstatic.com/firebasejs/10.12.2/firebase-auth.js";
import { getDatabase, ref, onValue, set, update, get } from "https://www.gstatic.com/firebasejs/10.12.2/firebase-database.js";

// MARJORIE FIREBASE PROJECT
const firebaseConfig = {
  apiKey: "AIzaSyCN5MFTQ5fsVjnLY79kNe3YkDRPrbIoH5Y",
  authDomain: "marjoriee-f48ef.firebaseapp.com",
  databaseURL: "https://marjoriee-f48ef-default-rtdb.firebaseio.com",
  projectId: "marjoriee-f48ef",
  storageBucket: "marjoriee-f48ef.firebasestorage.app",
  messagingSenderId: "828309284499",
  appId: "1:828309284499:web:79a65eae1c6c784f4ecf66",
  measurementId: "G-WE2HQQLPJY"
};

const DEFAULTS = {
  temperatureLow: 18, temperatureHigh: 35,
  humidityLow: 30, humidityHigh: 80,
  recipientEmail: "", emailEnabled: true, motionEmailEnabled: true
};

const app = initializeApp(firebaseConfig);
const auth = getAuth(app);
const db = getDatabase(app);
let allReadings = [];
let overviewChart, sensorChart;
let historyMode = "latest";
let toastTimer;

const $ = id => document.getElementById(id);
const fmt = value => Number(value).toFixed(1);
const dateToday = () => {
  const d = new Date();
  return `${d.getFullYear()}-${String(d.getMonth()+1).padStart(2,"0")}-${String(d.getDate()).padStart(2,"0")}`;
};
$("currentDate").textContent = new Date().toLocaleDateString("en-PH",{year:"numeric",month:"short",day:"numeric"});
$("historyDate").value = dateToday();

function toast(message) {
  const el = $("toast"); el.textContent = message; el.classList.add("show");
  clearTimeout(toastTimer); toastTimer = setTimeout(()=>el.classList.remove("show"),2800);
}
function setConnection(ok, text) {
  $("connectionDot").className = `dot ${ok ? "online" : "offline"}`;
  $("connectionText").textContent = text;
}
function statePill(id, on, onText="ON", offText="OFF") {
  const el = $(id); el.textContent = on ? onText : offText; el.className = `state-pill ${on ? "on" : "off"}`;
}
function thresholdStatus(value, low, high) {
  if (value < low) return ["LOW","alert"];
  if (value > high) return ["HIGH","alert"];
  return ["NORMAL","normal"];
}
function setChip(id, status) {
  const el = $(id); el.textContent = status[0]; el.className = `status-chip ${status[1]}`;
}
function makeChart(canvasId) {
  const ctx = $(canvasId);
  return new Chart(ctx, {
    type:"line",
    data:{labels:[],datasets:[
      {label:"Temperature °C",data:[],borderColor:"#38bdf8",backgroundColor:"#38bdf81c",tension:.35,fill:true,yAxisID:"y"},
      {label:"Humidity %",data:[],borderColor:"#67e8f9",backgroundColor:"#67e8f91a",tension:.35,fill:false,yAxisID:"y1"}
    ]},
    options:{responsive:true,maintainAspectRatio:false,interaction:{mode:"index",intersect:false},
      plugins:{legend:{labels:{color:"#a9c2d9",boxWidth:10,font:{size:10}}}},
      scales:{x:{ticks:{color:"#819bb4",maxTicksLimit:8},grid:{color:"#8fa9c215"}},
        y:{position:"left",ticks:{color:"#38bdf8"},grid:{color:"#8fa9c215"},title:{display:true,text:"°C",color:"#38bdf8"}},
        y1:{position:"right",ticks:{color:"#67e8f9"},grid:{drawOnChartArea:false},title:{display:true,text:"%",color:"#67e8f9"}}}}
  });
}
function renderCharts(rows) {
  const recent = rows.slice(-24);
  const labels = recent.map(r=>r.time.slice(0,5));
  [overviewChart,sensorChart].forEach(chart=>{
    if (!chart) return;
    chart.data.labels = labels;
    chart.data.datasets[0].data = recent.map(r=>r.temperature);
    chart.data.datasets[1].data = recent.map(r=>r.humidity);
    chart.update("none");
  });
}
function flattenData(snapshotValue) {
  const result=[];
  if (!snapshotValue || typeof snapshotValue!=="object") return result;
  Object.entries(snapshotValue).forEach(([date,times])=>{
    if (!times || typeof times!=="object") return;
    Object.entries(times).forEach(([time,reading])=>{
      if (reading && Number.isFinite(Number(reading.temperature)) && Number.isFinite(Number(reading.humidity))) {
        result.push({date,time,temperature:Number(reading.temperature),humidity:Number(reading.humidity)});
      }
    });
  });
  return result.sort((a,b)=>(a.date+a.time).localeCompare(b.date+b.time));
}
function tableRows(rows, target) {
  if (!rows.length) {
    $(target).innerHTML = `<tr><td colspan="4" class="empty">No sensor records found.</td></tr>`;
    return;
  }
  $(target).innerHTML = rows.slice().reverse().map(r=>`<tr><td>${r.date}</td><td>${r.time}</td><td>${fmt(r.temperature)} °C</td><td>${fmt(r.humidity)} %</td></tr>`).join("");
}
function refreshHistory() {
  const rows = historyMode==="date" ? allReadings.filter(r=>r.date===$("historyDate").value) : allReadings;
  tableRows(rows, "historyRows");
  $("historyCount").textContent = `${rows.length} record${rows.length===1?"":"s"} found`;
}
function renderReadings() {
  if (!allReadings.length) return;
  const latest=allReadings[allReadings.length-1];
  $("temperatureValue").textContent=fmt(latest.temperature);
  $("humidityValue").textContent=fmt(latest.humidity);
  $("sensorTemperature").textContent=fmt(latest.temperature);
  $("sensorHumidity").textContent=fmt(latest.humidity);
  $("lastUpdated").textContent=`${latest.date} ${latest.time}`;
  const settings=window.currentSettings||DEFAULTS;
  setChip("temperatureCondition",thresholdStatus(latest.temperature,Number(settings.temperatureLow),Number(settings.temperatureHigh)));
  setChip("humidityCondition",thresholdStatus(latest.humidity,Number(settings.humidityLow),Number(settings.humidityHigh)));
  tableRows(allReadings.slice(-6),"recentRows");
  renderCharts(allReadings);
}
function watchRealtimeData() {
  onValue(ref(db,".info/connected"),snap=>setConnection(snap.val()===true,snap.val()===true?"Firebase connected":"Firebase disconnected"));
  onValue(ref(db,"ESP32_Data"),snap=>{
    allReadings=flattenData(snap.val());
    renderReadings(); refreshHistory();
  },err=>{console.error(err);toast("Unable to read sensor data.");});
  onValue(ref(db,"Motion_Status/detected"),snap=>{
    const motion=snap.val()===true;
    $("motionValue").textContent=motion?"DETECTED":"CLEAR";
    $("sensorMotion").textContent=motion?"DETECTED":"CLEAR";
    setChip("motionCondition",motion?["MOTION","alert"]:["CLEAR","normal"]);
    statePill("dashPir",motion,"MOTION","CLEAR");
  });
  onValue(ref(db,"LED_Status"),snap=>{
    const v=snap.val()||{};
    statePill("dashLed1",v.LED1===true); statePill("dashLed2",v.LED2===true);
    $("ledActual1").textContent=v.LED1===true?"ON":"OFF";
    $("ledActual2").textContent=v.LED2===true?"ON":"OFF";
    $("ledVisual1").classList.toggle("on",v.LED1===true);
    $("ledVisual2").classList.toggle("on",v.LED2===true);
  });
  onValue(ref(db,"Activity8_Settings"),snap=>{
    const v={...DEFAULTS,...(snap.val()||{})};
    window.currentSettings=v;
    $("temperatureLow").value=v.temperatureLow;
    $("temperatureHigh").value=v.temperatureHigh;
    $("humidityLow").value=v.humidityLow;
    $("humidityHigh").value=v.humidityHigh;
    $("recipientEmail").value=v.recipientEmail||"";
    $("emailEnabled").checked=v.emailEnabled!==false;
    $("motionEmailEnabled").checked=v.motionEmailEnabled!==false;
    if(allReadings.length) renderReadings();
  });
}
async function saveLed(led,state) {
  try {
    await set(ref(db,`LED_Control/LED${led}`),state==="on");
    toast(`LED ${led} command saved: ${state.toUpperCase()}`);
  } catch(e) { console.error(e); toast("LED command failed. Check Firebase rules."); }
}
async function saveSettings() {
  const values={
    temperatureLow:Number($("temperatureLow").value),
    temperatureHigh:Number($("temperatureHigh").value),
    humidityLow:Number($("humidityLow").value),
    humidityHigh:Number($("humidityHigh").value),
    recipientEmail:$("recipientEmail").value.trim(),
    emailEnabled:$("emailEnabled").checked,
    motionEmailEnabled:$("motionEmailEnabled").checked
  };
  if (![values.temperatureLow,values.temperatureHigh,values.humidityLow,values.humidityHigh].every(Number.isFinite) ||
      values.temperatureLow>=values.temperatureHigh || values.humidityLow>=values.humidityHigh) {
    $("settingsMessage").textContent="Check the threshold ranges.";
    return;
  }
  if (values.recipientEmail && !/^[^\s@]+@[^\s@]+\.[^\s@]+$/.test(values.recipientEmail)) {
    $("settingsMessage").textContent="Enter a valid recipient email.";
    return;
  }
  try {
    await set(ref(db,"Activity8_Settings"),values);
    $("settingsMessage").textContent="Settings saved successfully.";
    toast("Alert settings saved.");
  } catch(e) { console.error(e); $("settingsMessage").textContent="Save failed. Check Firebase rules."; }
}
async function resetSettings() {
  try { await set(ref(db,"Activity8_Settings"),DEFAULTS); $("settingsMessage").textContent="Default settings restored."; toast("Defaults restored."); }
  catch(e){console.error(e);toast("Unable to reset settings.");}
}
function showSection(name) {
  document.querySelectorAll(".page-section").forEach(s=>s.classList.toggle("active",s.id===name));
  document.querySelectorAll(".nav-link").forEach(b=>b.classList.toggle("active",b.dataset.section===name));
  const titles={dashboard:"Dashboard",sensors:"Sensors",led:"LED Control",history:"History",settings:"Alert Settings"};
  $("pageTitle").textContent=titles[name]||"Dashboard";
  if(name==="history") refreshHistory();
}
document.querySelectorAll(".nav-link").forEach(b=>b.addEventListener("click",()=>showSection(b.dataset.section)));
document.querySelectorAll("[data-go]").forEach(b=>b.addEventListener("click",()=>showSection(b.dataset.go)));
document.querySelectorAll("[data-led]").forEach(b=>b.addEventListener("click",()=>saveLed(b.dataset.led,b.dataset.state)));
$("saveSettings").addEventListener("click",saveSettings);
$("resetSettings").addEventListener("click",resetSettings);
$("loadHistory").addEventListener("click",()=>{historyMode="date";refreshHistory();});
$("showAllHistory").addEventListener("click",()=>{historyMode="latest";refreshHistory();});
$("historyDate").addEventListener("change",()=>{if(historyMode==="date")refreshHistory();});

overviewChart=makeChart("overviewChart");
sensorChart=makeChart("sensorChart");

onAuthStateChanged(auth, user=>{
  if(user){watchRealtimeData();}
  else {
    signInAnonymously(auth).catch(err=>{
      console.error("Firebase anonymous sign-in failed:",err);
      setConnection(false,"Authentication failed");
      toast("Enable Anonymous sign-in in Firebase Authentication.");
    });
  }
});
