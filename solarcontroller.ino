#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <EEPROM.h>

/* ======= Definizione dei Pin ======= */
const uint8_t PIN_ADC   = A0;
const uint8_t PIN_RELAY = 8;     // driver relays (attivo-alto: HIGH = ON)
const uint8_t PIN_UP    = 3;
const uint8_t PIN_DN    = 4;
const uint8_t PIN_EN    = 5;     // ENTER (3s long-press = entra menu)
const uint8_t PIN_EXIT  = 6;     // tasto EXIT (salva & esce a cercare figa)

/* ======= Display ======= */
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
const uint8_t OLED_ADDR = 0x3C;
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

/* ======= Misura ======= */
const float VREF_V = 2.5;                 // AREF esterna
const float RT_OHM = 820000.0;            // 820k valore da aggiustare con trimmer 50k
const float RB_OHM = 30000.0;             // 30k seconda esistenza del partitore verso massa
const float SCALE_V_PER_COUNT = (VREF_V / 1023.0) * ((RT_OHM + RB_OHM) / RB_OHM);
const uint16_t SAMPLES = 32;
const uint16_t SAMPLE_DELAY_US = 200;
float CAL = 1.000;                        // calibrazione fine software meglio non usarla e darci di trimmer

/* ======= Debounce & repeat chiaro che qui si fa antirimbalzo e tempi di ripetizione dei tasti======= */
struct Btn
 {
  uint8_t pin; bool reading=HIGH, stable=HIGH; unsigned long t=0;
  const unsigned long db=25; bool pressedEvt=false;
  bool held=false; unsigned long tPress=0, tRpt=0;
  const unsigned long tHold=600, tEvery=110;
  void begin(uint8_t p){ pin=p; pinMode(pin, INPUT_PULLUP); }
  void update(){
    bool r = digitalRead(pin); unsigned long now=millis();
    if(r!=reading){ reading=r; t=now; }
    if(now - t >= db){
      if(reading!=stable)
      {
        stable=reading;
        if(stable==LOW){ pressedEvt=true; held=false; tPress=now; tRpt=now; }
      }
 }
    if(stable==LOW)
    {
      if(!held && (now - tPress >= tHold)){ held=true; }
      if(held && (now - tRpt >= tEvery)){ pressedEvt=true; tRpt=now; }
     } else { held=false; }
    }
  bool press(){ bool e=pressedEvt; pressedEvt=false; return e; }
  bool down()const{ return stable==LOW; }
    };

Btn bUp, bDn, bEn, bEx;

/* ======= EEPROM / Config ======= */
struct Settings 
{
  float vOn;   // Von = soglia alta: se Vbat >= Von -> RELAY ON (carica quando ALTA)
  float vOff;  // Voff = soglia bassa: se Vbat <= Voff -> RELAY OFF
  float cal;
};

const int EADDR = 0;
Settings cfg;

void loadSettings()
{
  EEPROM.get(EADDR, cfg);
  if (isnan(cfg.vOn) || isnan(cfg.vOff) || cfg.vOn<=0 || cfg.vOn>70 || cfg.vOff<0 || cfg.vOff>70 || isnan(cfg.cal) || cfg.cal<0.9 || cfg.cal>1.1)
  {
    cfg.vOn  = 56.0;
    cfg.vOff = 44.0;
    cfg.cal  = 1.000;
    EEPROM.put(EADDR, cfg);
  }
  CAL = cfg.cal;
}
void saveSettings(){ cfg.cal = CAL; EEPROM.put(EADDR, cfg); }

/* ======= Stato ======= */
bool relayOn=false;
unsigned long lastUi=0;

/* ======= ADC ======= */
uint16_t readADCavg(uint16_t n, uint16_t d)
{
  analogRead(PIN_ADC); delayMicroseconds(d);
  uint32_t acc=0; for(uint16_t i=0;i<n;i++){ acc+=analogRead(PIN_ADC); delayMicroseconds(d); }
  return (uint16_t)(acc/n);
}

float readVbat(){ return readADCavg(SAMPLES, SAMPLE_DELAY_US) * SCALE_V_PER_COUNT * CAL; }

/* ======= Relay ======= */
void setRelay(bool on){ relayOn = on; digitalWrite(PIN_RELAY, on ? HIGH : LOW); }
// Logica “carica quando ALTA”: ON sopra Von, OFF sotto Voff

void ctrlRelay(float v)
{
  if (!relayOn && v >= cfg.vOn)       setRelay(true);
  else if (relayOn && v <= cfg.vOff)  setRelay(false);
}

/* ======= Utilità testo ======= */
int textWidthPx(const char* s, uint8_t size=1){ int w=0; while(*s){ w+=6; ++s; } return w*size; }
void drawTitleCentered(const char* s)
{
  int w = textWidthPx(s,1);
  int x = (SCREEN_WIDTH - w)/2; if(x<0)x=0;
  display.setTextSize(1);
  display.setCursor(x,0);
  display.print(s);
}

/* ======= Barra batteria (16 tacche barre o quadratini) ======= */
// 0 tacche a Voff, 16 tacche a Von
float BAR_VMIN(){ return cfg.vOff; }
float BAR_VMAX(){ return cfg.vOn; }
const int BAR_COUNT=16;

int computeBars(float v)
{
  float vmin=BAR_VMIN(), vmax=BAR_VMAX();
  if (vmax <= vmin + 0.001f) return 0;
  float k=(v - vmin)/(vmax - vmin); if(k<0)k=0; if(k>1)k=1;
  int bars = (int)round(k * BAR_COUNT);
  if(bars<0)bars=0; if(bars>BAR_COUNT)bars=BAR_COUNT;
  return bars;
}

void drawBatteryBarLine(int bars){
  const int y = 12; // subito sotto il titolo da migliorare
  display.setTextSize(1);
  // E (empty) a sinistra
  display.setCursor(0,y); display.print(F("E"));
  // 16 tacche centrate
  int x0 = (SCREEN_WIDTH - (BAR_COUNT*6))/2;
  display.setCursor(x0, y);
  for(int i=0;i<BAR_COUNT;++i){ display.print(i<bars ? '|' : ' '); }
  // F (full) a destra
  int wF = textWidthPx("F",1);
  display.setCursor(SCREEN_WIDTH - wF, y); display.print(F("F"));
}

/* ======= Schermata principale ======= */
void drawHome(float v)
{
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  // Titolo centrato
  drawTitleCentered("Inverter control");

  // Barra (sotto il titolo)
  int bars = computeBars(v);
  drawBatteryBarLine(bars);

  // Vbatt una sola cifra decimale
  display.setTextSize(2);
  display.setCursor(0,30);
  display.print(F("Vbatt="));
  display.print(v,1);   // UNA cazzo di cifra decimale basta

  // Riga stato in basso: "inverter on/off"
  display.setTextSize(1);
  const char* st = relayOn ? "inverter on" : "inverter off";
  int w = textWidthPx(st,1);
  int x = (SCREEN_WIDTH - w)/2; if(x<0)x=0;
  display.setCursor(x,54);
  display.print(st);

  display.display();
}

/* ======= MENU (Von/Voff) ======= */
enum Mode { VIEW, MENU, EDIT_VON, EDIT_VOFF };
Mode ui=VIEW;
int menuIndex=0; // 0=Von, 1=Voff

void drawMenu()
{
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0,0); display.print(F("MENU (EXIT=save)"));
  display.setCursor(0,14); if(menuIndex==0) display.print(F("> ")); else display.print(F("  "));
  display.print(F("Von: ")); display.print(cfg.vOn,0);
  display.setCursor(0,26); if(menuIndex==1) display.print(F("> ")); else display.print(F("  "));
  display.print(F("Voff: ")); display.print(cfg.vOff,0);
  display.display();
}

void drawEdit(const char* label, float val)
{
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0,0); display.print(F("EDIT ")); display.print(label);
  display.setTextSize(2); display.setCursor(0,24); display.print(val,0);
  display.setTextSize(1); display.setCursor(0,54); display.print(F("UP/DN= +/-1V  EXIT=save"));
  display.display();
}

void clamp(float &v){ if(v<0)v=0; if(v>70)v=70; }

/* ======= Splash animato LTZ anche i nessuno come me vogliono dei momenti di gloria*/
void splashLTZ()
{
  display.clearDisplay(); display.display();

  // 1) LTZ slide-in (centrale)
  const int size = 4;
  const int y = 10;
  const int l_target_x = 6;
  const int t_target_x = 48;
  const int z_target_x = 88;

  for (int step=0; step<=16; step++){
    float k = step/16.0f;
    int lx = (int)(-40 + k*(l_target_x + 40));
    int tx = t_target_x;
    int ty = (int)(-24 + k*(y + 24));
    int zx = (int)(SCREEN_WIDTH + (z_target_x - SCREEN_WIDTH)*k);

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(size);
    display.setCursor(lx, y); display.print(F("L"));
    display.setCursor(tx, ty); display.print(F("T"));
    display.setCursor(zx, y); display.print(F("Z"));
    display.display();
    delay(50);
  }

  // 2) Scritta "Less Than Zero" che scorre in basso e rimane li a fa un cazzo
  const char* tagline = "Less Than Zero";
  int tw = 0; for (const char* p=tagline; *p; ++p) tw += 6; // size1 ~6px/char
  for(int x=SCREEN_WIDTH; x>= (SCREEN_WIDTH - tw - 10); x-=4)
  {
    // ridisegno il logo centrale
    display.setTextSize(size);
    display.setCursor(l_target_x, y); display.print(F("L"));
    display.setCursor(t_target_x, y); display.print(F("T"));
    display.setCursor(z_target_x, y); display.print(F("Z"));

    // scorrimento in basso
    display.setTextSize(1);
    display.setCursor(x, SCREEN_HEIGHT-10);
    display.print(tagline);

    display.display();
    delay(35);
    display.clearDisplay();
  }
  // testo centrato in basso
  display.setTextSize(size);
  display.setCursor(l_target_x, y); display.print(F("L"));
  display.setCursor(t_target_x, y); display.print(F("T"));
  display.setCursor(z_target_x, y); display.print(F("Z"));
  display.setTextSize(1);
  display.setCursor((SCREEN_WIDTH - tw)/2, SCREEN_HEIGHT-10);
  display.print(tagline);
  display.display();
  delay(900); // delay resta li  un po' per leggerlo bene Iscriveteci al canale!!!
}

/* ======= Setup pin e librerie odio i pin def di arduino ======= */
void setup()
{
  pinMode(PIN_RELAY, OUTPUT); digitalWrite(PIN_RELAY, LOW);
  pinMode(PIN_ADC, INPUT);
  analogReference(EXTERNAL); // AREF = 2.5V qui indichiamo al micro che la AREF è esterna

  bUp.begin(PIN_UP); bDn.begin(PIN_DN); bEn.begin(PIN_EN); bEx.begin(PIN_EXIT);

  Wire.begin();
  display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);

  splashLTZ(); // animazione alla Miazaki (scusa maestro)

  loadSettings();

  // Stato all'avvio in base alla tensione iniziale
  float v0 = readVbat();
  if (v0 >= cfg.vOn)       setRelay(true);   // batteria alta => attacca subito
  else if (v0 <= cfg.vOff) setRelay(false);  // batteria bassa => stacca
  else                     setRelay(false);  // intermedio imprevisti ed eventuali: OFF
}

void loop()
{
  bUp.update(); bDn.update(); bEn.update(); bEx.update();

  // Entra nel menu con ENTER tenuto per 3s dalla HOME
  if(ui==VIEW && bEn.down() && bEn.held){ ui=MENU; menuIndex=0; }

  float v = readVbat();
  ctrlRelay(v);

  switch(ui)
  {
    case VIEW:{
      if(millis()-lastUi>120){ lastUi=millis(); drawHome(v); }
  } break;

    case MENU:
    {
      if(bUp.press())   { menuIndex = (menuIndex+1)%2; }
      if(bDn.press())   { menuIndex = (menuIndex+1)%2; }
      if(bEn.press())   { ui = (menuIndex==0)?EDIT_VON:EDIT_VOFF; }
      if(bEx.press()){ saveSettings(); ui=VIEW; }
      if(millis()-lastUi>150){ lastUi=millis(); drawMenu(); }
    } break;

    case EDIT_VON:
    {
      static float val; static bool init=false; if(!init){ val=cfg.vOn; init=true; }
      if(bUp.press()) { val += 1.0; clamp(val); }
      if(bDn.press()) { val -= 1.0; clamp(val); }
      if(bEx.press() || (bEn.down() && bEn.held)){ cfg.vOn=val; saveSettings(); ui=MENU; init=false; }
      if(millis()-lastUi>120){ lastUi=millis(); drawEdit("Von", val); }
    } break;

    case EDIT_VOFF:
    {
      static float val; static bool init=false; if(!init){ val=cfg.vOff; init=true; }
      if(bUp.press()) { val += 1.0; clamp(val); }
      if(bDn.press()) { val -= 1.0; clamp(val); }
      if(bEx.press() || (bEn.down() && bEn.held)){ cfg.vOff=val; saveSettings(); ui=MENU; init=false; }
      if(millis()-lastUi>120){ lastUi=millis(); drawEdit("Voff", val); }
    } break;
  }
}
