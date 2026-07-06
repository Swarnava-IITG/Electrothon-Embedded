/**
* Name: Swarnava Pramanik
* Roll: 250102099
* 
* INFO: 
* Use # for backspace.
* Green led blink when access granted (one time for admin, twice for developer and 
* three times for designer).
* Red led blinks 3 times when wrong access code entered.
* Accesss Granted/Denied stays on LCD for 1 second
* Lockout for 15 seconds
* Password cleareds after 7 seconds of a new characted not being entered. By Default.
*
* EMERGENCY BUTTON When Pressed in LOCKOUT State Bypasses it.
*
* Current Hardcoded Passes: Admin:1234, Developer:A254, Designer:1732
*/

#include <LiquidCrystal_I2C.h>
#include <Keypad.h>

#include <WiFi.h>
#include <WiFiUdp.h>
#include <NTPClient.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>


#define PASS_LEN 4
#define VERIFIED_USERS 3
#define EMERGENCY_PIN 15
#define QUEUE_SIZE 10

/**
* led_blink class allows to blink an led a specified number of times with ease
*/
class led_blink{
  public:
    byte pin,blinks=3;
    int duration=1000,gap=500;

    unsigned long int last_time=0;
    unsigned long int current_time=0;

    bool blinking=false;
    bool state = LOW;
    byte blinked=0;

    led_blink(int pin,int duration,int blinks,int gap){
      this->pin = pin;
      this->duration = duration;
      this->blinks = blinks;
      this->gap = gap;
    }

    void blink(){
      if(!blinking){ 
        blinking=true;
        last_time=millis();
        current_time=millis();
      }
    }

    void spin(){
      if(!blinking) return;

      current_time=millis();

      if(current_time-last_time >= duration && state){
        state=LOW;
        last_time=millis();
        blinked++;

        if(blinked==blinks){
          blinked=0;
          blinking=false;
        }
      }
      else if(!state && current_time-last_time >= gap){
        state=HIGH;
        last_time=millis();
      }
      digitalWrite(pin,state);
    }
    
};
/////////////////////////////////////////////////////////////

/////////////////////////WiFi//////////////////////////
const char* ssid="Wokwi-GUEST";
const char* wifi_password = "";
const char* server_name = "http://webhook.site/0e9eeb5c-b3ec-4634-9c82-292939ede484";

WiFiUDP ntpUdp;
NTPClient timeClient(ntpUdp);
///////////////////////////////////////////////////////////

////////////////////////Queue////////////////////////////
JsonDocument queue[QUEUE_SIZE]={};
short head=0,tail=0;
bool queue_empty = true;
///////////////////////////////////////////////////////////

////////////////////////KEYPAD////////////////////////////////
const byte ROWS=4,COLS=4;
char keys[ROWS][COLS]={{'1','2','3','A'},
                       {'4','5','6','B'},
                       {'7','8','9','C'},
                       {'*','0','#','D'}};

byte rowpins[ROWS] = {13,12,14,27};
byte colpins[COLS] = {26,25,33,32};

Keypad keypad = Keypad(makeKeymap(keys),rowpins,colpins,ROWS,COLS);
///////////////////////////////////////////////////////////

/////////////////////LCD_I2C AND LEDS/////////////////////////////
LiquidCrystal_I2C lcd(0x27,16,2);

led_blink access_led = led_blink(4,100,3,100);
led_blink deny_led = led_blink(0,100,3,100);
///////////////////////////////////////////////////////////

/////////////////////VARIABLES/////////////////////////
enum STATES{TYPING,RESET,CHECK,GRANT_ACCESS,DENY_ACCESS,LOCKOUT,EMERGENCY_BYPASS,QUEUE_FULL};
STATES State = TYPING;

char password[PASS_LEN]={' ',' ',' ',' '};
byte cur_pos=0;

unsigned long int curr_time=0;
unsigned long int last_time=0;

short granted_user_id = -1;
byte failed_tries=0;

volatile bool emergency_switch = false;
//////////////////////////////////////////////////////////

///////////////////////RBAC///////////////////////////
enum Role{ADMIN,DEVELOPER,DESIGNER};

typedef struct{
  char id[4];
  Role userRole;
}User;

User VerifiedUsers[VERIFIED_USERS] = {{{'1','2','3','4'},ADMIN},
                         {{'A','2','5','4'},DEVELOPER},
                         {{'1','7','3','2'},DESIGNER}
                        };

const char* users[VERIFIED_USERS] = {"Admin","Developer","Designer"};
//////////////////////////////////////////////////////////

/////////////////////FUNCTION PROTOTYPES///////////////////////
void manageKeypadInput(void);
void stateMachine(void);
void statelogic(void);
short checkPassword(void);
void IRAM_ATTR handleEmergencyBypass(void);
void addLogToQueue(void);
void flushQueue(void);
bool isQueueFull(void);
//////////////////////////////////////////////////////////

void setup() {
  lcd.init();
  lcd.clear();
  lcd.setCursor(0,0);

  pinMode(access_led.pin, OUTPUT); //LEDS
  pinMode(deny_led.pin, OUTPUT);

  WiFi.begin(ssid,wifi_password);
  timeClient.begin();
  timeClient.setTimeOffset(19800);

  curr_time = last_time = millis();

  pinMode(EMERGENCY_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(EMERGENCY_PIN),handleEmergencyBypass,FALLING);

  // Serial.begin(115200);
}

void loop() {
  curr_time = millis();
  timeClient.update();

  stateMachine();
  stateLogic();

  flushQueue();

  access_led.spin();
  deny_led.spin();
}

/**
* @brief: Controls state switching and led blinking trigger
*/
void stateMachine(){
  if(emergency_switch){
    if(State == LOCKOUT){
      State = EMERGENCY_BYPASS;
      last_time = curr_time;
      lcd.clear();
    }
    else emergency_switch=false;
  }

  switch(State){
    case TYPING:
      if(curr_time - last_time >= 7000) State = RESET;
      else if(cur_pos == PASS_LEN) State  = CHECK;
      break;

    case CHECK:
      granted_user_id = checkPassword();
      lcd.clear();

      if(granted_user_id == -1){
        State = DENY_ACCESS;
        deny_led.blink();
      }
      else if(!isQueueFull()){
        State = GRANT_ACCESS;
        access_led.blinks = granted_user_id+1;
        access_led.blink();

        addLogToQueue();
      }
      else{
        State = QUEUE_FULL;
        deny_led.blink();
      }

      last_time = curr_time;
      break;

    case GRANT_ACCESS:
      failed_tries = 0;
      if(curr_time - last_time >= 1000) State = RESET;
      break;

    case DENY_ACCESS:
      if(curr_time - last_time >= 1000){
        if(failed_tries < 2){ 
          State = RESET;
          failed_tries++;
        }
        else{
          lcd.clear();
          State = LOCKOUT;
          failed_tries=0;
          last_time = curr_time;
        }
      }
      break;

    case LOCKOUT:
      if(curr_time - last_time >= 15000) State = RESET;
      break;

    case EMERGENCY_BYPASS:
      if(curr_time - last_time >= 1000){
        State = RESET;
        emergency_switch=false;
      }
      break;

    case QUEUE_FULL:
      if(curr_time - last_time >= 1000) State = RESET;
      break;

    case RESET:
      lcd.clear();
      State = TYPING;
      last_time = curr_time;
      break;

    default: lcd.print("ERROR!!!");
  }
}


/**
* @brief: Controls State based Output like LCD Output and Keyboard Inputs
*/
void stateLogic(){
  int time_left = 0;

  switch(State){
    case TYPING:
      manageKeypadInput();

      lcd.setCursor(0,0);
      for(char c:password){
        lcd.print(c==' '?c:'*'); //Masking
      }

      time_left = 7-(int)((curr_time-last_time)/1000);
      lcd.setCursor(0,1);
      lcd.print("Time Left: ");
      lcd.print(time_left);
      break;
    
    case GRANT_ACCESS:
      lcd.setCursor(0,0);
      lcd.print("ACCESS GRANTED!!");
      lcd.setCursor(0,1);
      lcd.print(users[granted_user_id]);
      break;

    case DENY_ACCESS:
      lcd.setCursor(0,0);
      lcd.print("ACCESS DENIED!!!");
      break;

    case LOCKOUT:
      lcd.setCursor(0,0);
      lcd.print("FAILED 3 TIMES!!");

      time_left = 15-(int)((curr_time-last_time)/1000);
      lcd.setCursor(0,1);
      lcd.print("Time Left: ");
      lcd.print(time_left);
      lcd.print(" ");
      break;

    case EMERGENCY_BYPASS:
      lcd.setCursor(0,0);
      lcd.print("Emergency Bypass");
      break;

    case QUEUE_FULL:
      lcd.setCursor(0,0);
      lcd.print("Memory Full!!!");
      lcd.setCursor(0,1);
      lcd.print("Retry again...");
      break;

    case RESET:
      granted_user_id = -1;
      for(int i=0;i<PASS_LEN;i++) password[i] = ' ';
      cur_pos=0;
      break;

    case CHECK: break;

    default: lcd.print("ERROR!!!");
  }
}

/**
* @brief: reads and stores keypad inputs
*/
void manageKeypadInput(){
  char key = keypad.getKey();
  if(!key) return;

  if(key=='#' && cur_pos>0){
    cur_pos--;
    password[cur_pos] = ' ';
    last_time = curr_time;
  }
  else if(key!='#' && (cur_pos < PASS_LEN)){
    password[cur_pos] = key;
    cur_pos++;
    last_time = curr_time;
  }
}

/**
* @brief: Cross Checks entered password with list of hardcoded users(VerifiedUsers)
* @return: the array pos of user if password matched, -1 otherwise
*/
short checkPassword(){
  for(byte i=0;i<VERIFIED_USERS;i++){
    bool matched = true;

    for(int j=0;j<PASS_LEN;j++){
      if(password[j] != VerifiedUsers[i].id[j]){
        matched = false;
        break;
      }
    }

    if(matched) return i;
  }
  return -1;
}

/**
* @brief: triggers emergency_switch on button press 
*/
void IRAM_ATTR handleEmergencyBypass(){
  emergency_switch=true;
}

/**
* @brief: adds a log to the queue
*/
void addLogToQueue(){
  if(isQueueFull()) return;
  queue_empty = false;

  queue[tail].clear();
  queue[tail]["user"] = users[granted_user_id];

  String time = timeClient.getFormattedTime();
  queue[tail]["timestamp"] = time;

  tail = (tail == QUEUE_SIZE-1)?0:tail+1;
}

/**
* @brief: flushes all the entries to the internet when connection present
*/
void flushQueue(){
  while(!queue_empty && WiFi.status() == WL_CONNECTED){
    WiFiClient client;
    HTTPClient http;

    http.begin(client,server_name);
    http.addHeader("Content-Type","application/json");

    String entry;
    serializeJson(queue[head],entry);

    int response = http.POST(entry);
    http.end();

    if(response > 0){
      head = (head == QUEUE_SIZE-1)?0:head+1;
      if(head==tail) queue_empty = true;
    }
    else break;
 
  }
}

/**
* @brief: checks is queue full
* @return: true if queue full, false otherwise
*/
bool isQueueFull(){
  return head==tail && !queue_empty;
}
