#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WebSocketsClient.h>
#include <DHT.h>
#include <DHT_U.h>
#include <NewPing.h>

//Concerning Pins:
#define buzzer_pin D5
#define trigger_pin D1
#define echo_pin D2
#define indicator D4
#define battery_pin A0
#define hatch_Pin D6
#define reset_hold D7
#define DHT D3 //Uses DHT11 for TMP & Humidity

//Dev Prameter:
#define VerboseON 1
#define debug(x) Serial.println(x); 

//Concerning Indicator================================================================



//Concerning Audio===================================================================


//Concerning Data Retrieval=========================================================
struct pack
{
int distance;
float humidity;
float temperature;
bool hatch_state;
int battery_level;
};
pack data_out;

//Humidity and temperature
DHT_Unified dht(DHT, DHT11);
sensors_event_t event;
float humidity;
float temperature; //Filtering moved to the node (For better battery management);
//misc (library stuff)
uint32_t delayMS;

// setting up unfreezing delays
unsigned long dht_action;
unsigned long ultrasonic_action;

void fetch_temp()
{
   if(millis()-dht_action > 1000)
   {
   
   dht.temperature().getEvent(&event); 
   temperature=event.temperature;
   dht.humidity().getEvent(&event);
   humidity=event.relative_humidity;
   dht_action = millis();
   }
}

//Distance retrieval
int distance;
unsigned long fetchingMicros;
byte fetching_index;

#define moving_average_iterations 8

void getDistancesRaw();

byte distance_buffer_state=1; //can't be null
byte median_iterations=3; //to be used later

int distance_buffer[moving_average_iterations];


unsigned long distance_sum;

byte moving_average_index = 0;
byte moving_average_start = 0;
byte iterable_index=0;


int Audio_Freq;

//#define sound(freq) (Audio_Freq=freq)

#define sound(freq) tone(buzzer_pin, freq)

#define sound_partitions 6
#define sound_IDs 16

#define audio_scroll_up 0
#define audio_scroll_down 1
#define audio_value_inc 2
#define audio_value_dec 3
#define audio_boot 4
#define audio_shut_down 5
#define audio_home 6
#define audio_value_edit 7
#define audio_button_push 8
#define audio_cycle 9
#define audio_fail 10
#define audio_start 11
#define audio_finished 12
#define audio_connected 13
#define audio_disconnected 14
#define audio_webCMD 15

int sound_sets[sound_IDs][sound_partitions]={
{760},                  //scroll up 0
{560},                  //scroll down 1
{780,1290},             //inc 2
{1290,780},             //dec 3
{444,652,866,1112},      //boot 4
{1000,840},             //shut down 5
{560},                  //home 6
{1033,0,1033},          //edit 7
{450,670},              //Button 8
{310,0,310,0,310},      //cycle 9
{80,0,80},              //fail 10
{840,770,0,840,1000},   //start 11
{445,660,890}           //finished 12
,{660,890}              //Connected 13
,{445,660},             //Disconnected 14
{890}                   //Coms 15
}; 

unsigned long soundMillis[sound_IDs][sound_partitions]={
{180}                      //scroll up 0      
,{180}                      //scroll down 1
,{120,80}                   //inc 2
,{120,80}                   //dec 3
,{150,100,50,400}                  //boot 4
,{200,300}                  //shut down 5
,{160}                      //home 6
,{150,150,150}              //edit 7
,{200,50}                   //button 8
,{200,200,200,200,200}      //cycle 9
,{200,200,350}              //fail 10
,{200,100,300,100,200}      //start 11
,{500,400,300}              //finished 12
,{500,400,300}              //Connceted 13
,{500,400,300}              //Disconnected 14
,{200}                      //Coms 15
};                
                    
byte sound_set_width[sound_IDs] = {1,1,2,2,4,2,1,3,2,5,3,5,3,2,2,1};
byte sound_priority[sound_IDs]; //later to be implemented, which sound cancels which :)
bool isSounding;
unsigned long sound_partition_reference;
byte sound_partition_index; //3 stages of sound or beyond, each stage acts like an index for the array of type of sounds, reset this index when overriding a sound
byte sound_ID;
bool willPlay=1;
bool audioConflict=1;

#define mute 0
#define alarms 1
#define minimal 2
#define all 3
byte audio_mode = 3;

void play_audio(byte sound_to_play)
{
    sound_partition_index=0;
    isSounding=1;
    sound_ID=sound_to_play;
    sound_partition_reference=millis();

    switch (audio_mode)
    {
    case mute:
    willPlay=0;
    break;

    case alarms:
    sound_ID >10? willPlay=1:willPlay=0; 
    break;

    case minimal:
    sound_ID>6?willPlay=1:willPlay=0;
    if(sound_ID!=audio_button_push){audioConflict=0;} //we giving the priority to these sounds except button push
    break;
    
    default:
    willPlay=1;
    break;
    }

    if(willPlay){sound(sound_sets[sound_ID][sound_partition_index]);}
}

void performAudioFeedback()
{
    if(isSounding && willPlay)
    {
             //this is quite unoptimized as it'll keep filling the PWM buffer with this freq each loop cycle but eh, can optimize later when this becomes a problem
            if(millis()-sound_partition_reference>=soundMillis[sound_ID][sound_partition_index])
            {
                sound_partition_index++;
                sound(sound_sets[sound_ID][sound_partition_index]);
                sound_partition_reference=millis();
            }
            
            if(sound_partition_index>sound_set_width[sound_ID]){isSounding=0;}
    }else
    {
        //sound(0);
        noTone(buzzer_pin);
        audioConflict=1;
    }
}

unsigned int Audio_Millis;
bool buzzer_pinState;
void performTone()
{
    if(Audio_Freq==0){
        digitalWrite(buzzer_pin,0);
    }else{
    if(millis() - Audio_Millis >= 1/(Audio_Freq*2))
    {
        buzzer_pinState= !buzzer_pinState;
        digitalWrite(buzzer_pin,buzzer_pinState);
    }
    }
}


#define editing_mode 1
#define scrolling_mode 0

unsigned long Debounce_ok; 

#define maximum_page_index 1
#define minimum_page_index 0


IRAM_ATTR void OKISR()
{
    if(millis()-Debounce_ok>=120)
    {
        if(editing_mode)
        {
            // play_audio(audio_button_push);
        }
        Debounce_ok=millis();
    }
} //we could reset the fetch timer here for convenience but like.  .  . cpu is weak man...


NewPing sonar(trigger_pin,echo_pin,1000);

void fetch_distance() //execute @ max every 100ms
{ 

    if(micros()-fetchingMicros>=10)
    {
      if(moving_average_index==moving_average_start){moving_average_start++;}
      istance_buffer[moving_average_index]= (int)sonar.ping()*0.17;

      distance_sum+=-distance_buffer[moving_average_start]+distance_buffer[moving_average_index];
      distance = distance_sum/moving_average_iterations;

      moving_average_start==(moving_average_iterations-1)?moving_average_start=0:moving_average_start++;
      moving_average_index==(moving_average_iterations-1)?moving_average_index=0:moving_average_index++;
    }
}

//Packing and framing data;
int last_battery_level;
int battery_level=0;
bool is_charging;
unsigned long battery_monitoring_interval;

void readBattery()
{
    if(millis()-battery_monitoring_interval>=500){
    battery_level =  constrain(map(analogRead(battery_pin),320,500,0,100),0,100);
    if(battery_level>100||last_battery_level-battery_level<-4)
    {
        if(battery_level>100){battery_level=100;}
        is_charging = 1;
        //play_audio(audio_cycle);
    }else
    {
        is_charging=0;
    }
        last_battery_level = battery_level;
        battery_monitoring_interval = millis();
    }

}


//IO and Stats retrieval


void fetch_IO()
{
  data_out.hatch_state=digitalRead(hatch_Pin);
  readBattery();
  data_out.battery_level=battery_level;
}


void packData()
{
  fetch_distance();
  data_out.distance = distance; //A lot of optimization can be done here, recheck the code.
  fetch_IO();
  fetch_temp();
  data_out.temperature = temperature;
  data_out.humidity = humidity;
}


//Concerning Coms ======================================================================================================
WebSocketsClient webSocket;
IPAddress local_IP(4,4,4,100);
IPAddress gateway(4,4,4,100);
IPAddress subnet(255,255,255,0);
const char* ssid     = "Levler@1";
const char* password = "ASCE-123#";

byte coms_mode=2; //0 = espnow, 1=hotspot, 2=connect to a network.
uint8_t coms_status; //if I'd ever need to do something with a coms Flag

#define cStatus_offline 0
#define cStatus_disconnected 1
#define cStatus_connected 2
#define cStatus_transmission 3
#define cStatus_Reception 4
#define cStatus_Error 5

uint8_t * data_ptr = (uint8_t*) &data_out; 

bool enable_transmit=0;

// String msgBuffer;
// int msgBufferIndex;
// int entryIndex;

void webSocketEvent(WStype_t type, uint8_t * payload, size_t length) 
{
          switch(type) 
            {
              case WStype_DISCONNECTED:
              digitalWrite(indicator,0);
              enable_transmit=0;
              break;

              case WStype_CONNECTED: 
              {
              digitalWrite(indicator,1);
              enable_transmit = 1;
              }
              break;

              case WStype_TEXT:
              break;

              case WStype_BIN:
              break;
              }
}


//Concerning non-volatility and economy
void sleep()
{
  ESP.deepSleep(5E6);
}


void setup() {
  //CPU
  system_update_cpu_freq(160);  

  // initializing pins.
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(reset_hold,OUTPUT); 
  pinMode(buzzer_pin,OUTPUT);
  pinMode(hatch_Pin,INPUT_PULLUP);
  pinMode(trigger_pin,OUTPUT);
  pinMode(echo_pin,INPUT);
  
  //Configuring IO
  digitalWrite(reset_hold,1);
  digitalWrite(LED_BUILTIN,HIGH);

  attachInterrupt(digitalPinToInterrupt(hatch_Pin), OKISR, FALLING);

  //Initializing instances (room for optimization here)
  //DHT
  sensor_t sensor;
  dht.begin();
  dht.temperature().getSensor(&sensor);
  dht.humidity().getSensor(&sensor);

  //Serial
  Serial.begin(9600);
  Serial.println("I am awake!");

  //WiFi
  if(coms_mode==2)
  {
  WiFi.begin(ssid,password);
  }

  while ( WiFi.status() != WL_CONNECTED ) 
  {
  digitalWrite(buzzer_pin,1);
  delay ( 100 );
  digitalWrite(buzzer_pin,0);
  delay(300);
  Serial.print (".");
  }
  delay(10);
  Serial.print("Connected to ");
  Serial.println(WiFi.getHostname());

  //Websocket
  webSocket.begin("4.4.4.100",80,"/"); //initiate the websocket only when there's connectivity, save resources otherwise.
  webSocket.onEvent(webSocketEvent);


  //setting up variables
  dht_action = millis();
  ultrasonic_action = millis();

}

void loop() {

  readBattery();
  webSocket.loop();
 
  packData();
  Serial.println(data_out.distance);

  webSocket.sendBIN(data_ptr,sizeof(data_out));

  performAudioFeedback();
}